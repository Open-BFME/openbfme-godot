// OpenBFME unit tests. GPL-3.0.
// BFME2 1.06 beside RotWK 2.01 (docs/EDITIONS.md): the economy's edition variant (GameLogic/EconomyEditionRules.h), each rule in both editions; the
// LivingWorldCampaign rows AddPlayer and Tutorial, which only BFME2 1.06's data uses; and the field row BFME2 1.06 has and RotWK 2.01 dropped.
//
// Every expected number is worked out by hand from the two game.dat files (the addresses stand at the rules), never from the engine's output.

#include "doctest.h"

#include "EconTestUtil.h"
#include "ProdTestUtil.h"
#include "RetailTestMount.h"
#include "ScriptTestUtil.h"

#include "Common/BuildAssistant.h"
#include "Common/INIException.h"
#include "Common/PlayerHeroList.h"
#include "GameLogic/AttributeModifiers.h"
#include "GameLogic/CreateAHeroSystem.h"
#include "GameLogic/Damage.h"
#include "GameLogic/EconomyEditionRules.h"
#include "GameLogic/ExperienceLevels.h"
#include "GameLogic/LivingWorld/LivingWorldData.h"
#include "GameLogic/LivingWorld/LivingWorldLogic.h"
#include "GameLogic/Object/RetailObjectWorld.h"
#include "GameLogic/ScriptEngine/ScriptActions.h"
#include "GameLogic/SelfDestruct.h"
#include "GameLogic/SimMath.h"

#include <memory>
#include <string>
#include <vector>

namespace
{
constexpr GameEdition kEditions[] = { GameEdition::RotWK201, GameEdition::BFME2_106 };
bool isBfme2(GameEdition e)
{
	return e == GameEdition::BFME2_106;
}

const char kObjects[] =
	"Object Market\n"
	"  KindOf = SELECTABLE STRUCTURE\n"
	"End\n"
	"Object Mint\n"
	"  KindOf = SELECTABLE STRUCTURE\n"
	"  Behavior = AutoDepositUpdate ModuleTag_Deposit\n"
	"    DepositTiming = 6000\n"
	"    DepositAmount = 25\n"
	"    Upgrade = Upgrade_Harvest\n"
	"    UpgradeBonusPercent = 150%\n"
	"    UpgradeMustBePresent = ANY +Market\n"
	"  End\n"
	"End\n"
	"Object Outpost\n"
	"  KindOf = SELECTABLE STRUCTURE\n"
	"  CommandPointBonus = 50\n"
	"End\n"
	"Object Pikeman\n"
	"  KindOf = SELECTABLE INFANTRY\n"
	"  CommandPoints = 4\n"
	"  TransportSlotCount = 1\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"End\n"
	"Object Band\n"
	"  KindOf = HORDE SELECTABLE\n"
	"  Body = ImmortalBody ModuleTag_Body\n"
	"    MaxHealth = 1\n"
	"  End\n"
	"  Behavior = HordeContain ModuleTag_Contain\n"
	"    RankInfo = RankNumber:1 UnitType:Pikeman Position:X:50 Y:0 Position:X:50 Y:20 Position:X:50 Y:-20\n"
	"    InitialPayload = Pikeman 3\n"
	"  End\n"
	"End\n"
	"Object Wagon\n"
	"  KindOf = SELECTABLE VEHICLE TRANSPORT\n"
	"  CommandPoints = 10\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"  Behavior = TransportContain ModuleTag_Contain\n"
	"    Slots = 5\n"
	"    PassengerFilter = ANY +INFANTRY\n"
	"    InitialPayload = Pikeman 2\n"
	"  End\n"
	"End\n";

struct EconFx : econtest::Fx
{
	explicit EconFx(GameEdition edition) : Fx(kObjects) { logic->setEdition(edition); }
	int usage(const char *name) { return player(name)->commandPoints().getUsage(); }
	int bonus(const char *name) { return player(name)->commandPoints().getBonus(); }
	void threePlayers()
	{
		SkirmishSetup setup;
		setup.players.push_back({ "Alice", "FactionA", true, 0, 0, 0 });
		setup.players.push_back({ "Bob", "FactionB", false, 1, 0, 1 });
		setup.players.push_back({ "Carol", "FactionA", false, 2, 0, 2 });
		REQUIRE(players.setupSkirmish(setup).empty());
	}
};

void checkPair(EconFx &f, const char *name, int start, int cap)
{
	INFO(name);
	f.economy().initAllCommandPoints();
	CHECK(f.player(name)->commandPoints().getBase() == start);
	CHECK(f.player(name)->commandPoints().getCap() == cap);
}
} // namespace

TEST_CASE("economy editions: each rule's side is the one both game.dat files show (EconomyEditionRules.h)")
{
	using namespace EconomyEditionRules;
	for (GameEdition e : kEditions)
	{
		const bool b2 = isBfme2(e);
		CHECK(commandPointsSplitByGameKind(e) == !b2);
		CHECK(autoDepositTruncatesBeforeMultiplier(e) == b2);
		CHECK(createAHeroCostsItsPowers(e) == !b2);
		CHECK(createAHeroRevivalIsDiscounted(e) == !b2);
		CHECK(productionModifierDividesTotalTime(e) == b2);
		CHECK(startedQueueEntryGoesFirst(e) == !b2);
		CHECK(objectRemembersUpgradeCost(e) == !b2);
		CHECK(ownerChangeMovesCommandPoints(e) == !b2);
	}
}

TEST_CASE("economy editions: command points: BFME2 takes the live player count's pair in every multiplayer game, RotWK splits by the game kind (RW 0x6A7C86 / BFME2 0x6A71BC)")
{
	for (GameEdition e : kEditions)
	{
		INFO("BFME2 " << isBfme2(e));
		EconFx f(e);
		EconomyContext &c = f.economy().context();
		// a skirmish (kind 3) is the same in both: two players, the MP2 pair
		checkPair(f, "Alice", 100, 1000);
		checkPair(f, "Bob", 100, 1000);
		// a War of the Ring battle (kind 0): RotWK's own multiplayer test says no there (RW 0x6254A1), so the human gets the solo pair, the computer the AI pair
		c.gameKind = 0;
		c.livingWorld = true;
		checkPair(f, "Alice", 100, isBfme2(e) ? 1000 : 150);
		checkPair(f, "Bob", isBfme2(e) ? 100 : 600, isBfme2(e) ? 1000 : 650);
		// any other kind of multiplayer game with three players: RotWK keeps the MP2 pair (RW 0x6A7CEB), BFME2 takes MP3's
		f.threePlayers();
		c.gameKind = 1;
		c.livingWorld = false;
		checkPair(f, "Alice", 100, isBfme2(e) ? 875 : 1000);
		c.gameKind = 3;
		checkPair(f, "Alice", 100, 875);
		// a campaign map is the same in both
		c.gameKind = 0;
		c.gameMode = EconomyContext::MODE_SINGLE_PLAYER;
		checkPair(f, "Alice", 100, 150);
		checkPair(f, "Bob", 600, 650);
	}
}

TEST_CASE("economy editions: AutoDepositUpdate: BFME2 truncates before and after the multiplayer multiplier, RotWK once (RW 0x89DC9C / BFME2 0x89A4E3)")
{
	for (GameEdition e : kEditions)
	{
		INFO("BFME2 " << isBfme2(e));
		EconFx f(e);
		Player *alice = f.player("Alice");
		f.economy().settings().multiPlayMoneyMult[1] = 1.5f; // two players: MP2
		// 25 * 1.5 * 1.5 = 56.25; BFME2: 37.5 -> 37, 37 * 1.5 = 55.5 -> 55
		const int paid = isBfme2(e) ? 55 : 56;
		CHECK(f.economy().autoDepositAmount(*alice, 25, 1.5f) == paid);
		CHECK(f.economy().autoDepositAmount(*alice, 25, 1.0f) == 37);
		CHECK(f.economy().autoDepositAmount(*alice, 0, 1.5f) == 0);
		// the same through a building
		f.makeAt("Mint", "Alice", 100.0f, 100.0f);
		f.makeAt("Market", "Alice", 160.0f, 100.0f);
		alice->addCompletedUpgrade("Upgrade_Harvest");
		const std::uint32_t before = alice->getMoney()->countMoney();
		f.frames(30); // DepositTiming 6000 ms
		CHECK(alice->getMoney()->countMoney() == before + (std::uint32_t)paid);
		// no multiplayer multiplier in a campaign: one truncation in both
		f.economy().context().gameMode = EconomyContext::MODE_SINGLE_PLAYER;
		CHECK(f.economy().autoDepositAmount(*alice, 25, 1.5f) == 37);
	}
}

TEST_CASE("economy editions: an ordinary owner change moves the object's command points in RotWK only (RW 0x696F2D / BFME2's onCapture 0x6966A0)")
{
	for (GameEdition e : kEditions)
	{
		INFO("BFME2 " << isBfme2(e));
		EconFx f(e);
		Object *outpost = f.makeAt("Outpost", "Alice", 100.0f, 100.0f);
		Object *man = f.makeAt("Pikeman", "Alice", 200.0f, 100.0f);
		REQUIRE(f.bonus("Alice") == 50);
		REQUIRE(f.usage("Alice") == 4);
		outpost->setTeam(f.teamOf("Bob"));
		man->setTeam(f.teamOf("Bob"));
		REQUIRE(outpost->getControllingPlayer() == f.player("Bob"));
		CHECK(f.bonus("Alice") == (isBfme2(e) ? 50 : 0));
		CHECK(f.bonus("Bob") == (isBfme2(e) ? 0 : 50));
		CHECK(f.usage("Alice") == (isBfme2(e) ? 4 : 0));
		CHECK(f.usage("Bob") == (isBfme2(e) ? 0 : 4));
		// its end takes them from the player who owns it then (RW 0x68E114 / BFME2 0x68DAB9, the same code): BFME2's Alice keeps hers, Bob goes below zero
		man->removeFromPlayerCommandPoints();
		CHECK(f.usage("Alice") == (isBfme2(e) ? 4 : 0));
		CHECK(f.usage("Bob") == (isBfme2(e) ? -4 : 0));
	}
}

TEST_CASE("economy editions: a player's assets handed over (transferAssetsFromThat): BFME2 moves each object's command points with its contents (BFME2 0x6AEBE7, 0x690DBB)")
{
	for (GameEdition e : kEditions)
	{
		INFO("BFME2 " << isBfme2(e));
		{
			// a horde of three members of 4 (the horde itself never counts, RW 0x6A7FAA). BFME2 skips the members (status HORDE_MEMBER), the horde brings them
			EconFx f(e);
			f.makeAt("Band", "Alice", 100.0f, 100.0f);
			REQUIRE(f.usage("Alice") == 12);
			SelfDestruct::transferAssetsFromThat(*f.logic, *f.player("Bob"), *f.player("Alice"), false);
			CHECK(f.usage("Alice") == 0);
			CHECK(f.usage("Bob") == 12);
		}
		{
			// a transport: 10 and two passengers of 4. The passengers are on the leaver's list too, so BFME2 counts them twice
			EconFx f(e);
			Object *wagon = f.makeAt("Wagon", "Alice", 100.0f, 100.0f);
			REQUIRE(wagon->getContain()->getContainCount() == 2);
			REQUIRE(f.usage("Alice") == 18);
			SelfDestruct::transferAssetsFromThat(*f.logic, *f.player("Bob"), *f.player("Alice"), false);
			CHECK(f.usage("Alice") == (isBfme2(e) ? -8 : 0));
			CHECK(f.usage("Bob") == (isBfme2(e) ? 26 : 18));
		}
	}
}

TEST_CASE("economy editions: the script actions that give units to a player move the command points in both games (BFME2 0x7BD8E6 and 0x79D9AE)")
{
	using namespace scripttest;
	for (GameEdition e : kEditions)
	{
		INFO("BFME2 " << isBfme2(e));
		ScriptGame g;
		LogicModules::registerAll(g.lw.w.modules);
		REQUIRE(g.lw.w.load(kObjects, INI_LOAD_OVERWRITE, "units.ini").empty());
		g.lw.logic->setEdition(e);
		g.lw.logic->settings().bodyThresholdsLoaded = true;
		g.lw.logic->settings().unitDamagedThreshold = 0.65f;
		g.lw.logic->settings().unitReallyDamagedThreshold = 0.4f;
		g.start();
		auto usage = [&](const char *name) { return g.lw.players.findPlayerWithName(name)->commandPoints().getUsage(); };
		Object *band = g.lw.make("Band", g.lw.teamOf("Alice"));
		band->setName("U");
		REQUIRE(usage("Alice") == 12);
		ScriptActions::execute(g.engine(), act("NAMED_TRANSFER_OWNERSHIP_PLAYER", { sp(14, "U"), sp(11, "Bob") }));
		REQUIRE(band->getControllingPlayer() == g.lw.players.findPlayerWithName("Bob"));
		CHECK(usage("Alice") == 0);
		CHECK(usage("Bob") == 12);
		// a whole team, the horde and a single unit
		g.lw.make("Pikeman", g.lw.teamOf("Bob"));
		REQUIRE(usage("Bob") == 16);
		ScriptActions::execute(g.engine(), act("TEAM_TRANSFER_TO_PLAYER", { sp(3, "Bob/teamBob"), sp(11, "Alice") }));
		CHECK(usage("Alice") == 16);
		CHECK(usage("Bob") == 0);
		// a team that joins another player's team (BFME2 0x7C025E: the same hand-over)
		ScriptActions::execute(g.engine(), act("TEAM_MERGE_INTO_TEAM", { sp(3, "Alice/teamAlice"), sp(3, "Bob/teamBob") }));
		CHECK(usage("Alice") == 0);
		CHECK(usage("Bob") == 16);
	}
}

namespace
{
const char kProdObjects[] =
	"Object WarBarracks\n"
	"  KindOf = STRUCTURE SELECTABLE\n"
	"  CommandSet = WarBarracksSet\n"
	"  Behavior = AttributeModifierPoolUpdate ModuleTag_Pool\n"
	"  End\n"
	"  Behavior = ProductionUpdate ModuleTag_PU\n"
	"    MaxQueueEntries = 9\n"
	"    QuantityModifier = Squire 3\n"
	"  End\n"
	"  Behavior = CommandSetUpgrade ModuleTag_Walls\n"
	"    TriggeredBy = Upgrade_Walls\n"
	"    CommandSet = WarBarracksSet\n"
	"  End\n"
	"  Behavior = QueueProductionExitUpdate ModuleTag_Q\n"
	"    UnitCreatePoint = X:0.0 Y:-20.0 Z:0.0\n"
	"    NaturalRallyPoint = X:30.0 Y:-50.0 Z:0.0\n"
	"    ExitDelay = 10000\n"
	"  End\n"
	"End\n"
	"Object Squire\n"
	"  KindOf = SELECTABLE INFANTRY\n"
	"  BuildCost = 100\n"
	"  BuildTime = 2.0\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"End\n"
	"Object Builder\n"
	"  KindOf = SELECTABLE INFANTRY DOZER\n"
	"  BuildCost = 100\n"
	"  BuildTime = 10.0\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"End\n"
	"CommandButton Command_Soldier\n  Command = UNIT_BUILD\n  Object = Soldier\nEnd\n"
	"CommandButton Command_Squire\n  Command = UNIT_BUILD\n  Object = Squire\nEnd\n"
	"CommandButton Command_Builder\n  Command = UNIT_BUILD\n  Object = Builder\nEnd\n"
	"CommandSet WarBarracksSet\n  1 = Command_Soldier\n  2 = Command_Squire\n  3 = Command_Builder\nEnd\n";

struct ProdFx : prodtest::ProdWorld
{
	AttributeModifierStore modifiers;
	AttributeModifierStore *const savedModifiers = TheAttributeModifierStore;
	ProductionUpdate *queue = nullptr;
	Object *barracks = nullptr;
	explicit ProdFx(GameEdition edition)
	{
		TheAttributeModifierStore = &modifiers;
		modifiers.registerBlock(w.fx.env.blocks);
		logic->setEdition(edition);
		load(prodtest::kBarracksObjects);
		load("ModifierList FastWork\n  Category = LEADERSHIP\n  Duration = 600000\n  Modifier = PRODUCTION 150%\nEnd\n"
			 "Upgrade Upgrade_Walls\n  Type = OBJECT\n  BuildTime = 10.0\n  BuildCost = 300\nEnd\n"
			 "Upgrade Upgrade_Banners\n  Type = PLAYER\n  BuildTime = 10.0\n  BuildCost = 200\nEnd\n");
		load(kProdObjects);
		alice()->getMoney()->deposit(10000, false);
		barracks = make("WarBarracks", teamOf("Alice"));
		queue = dynamic_cast<ProductionUpdate *>(barracks->getProductionUpdate());
		REQUIRE(queue != nullptr);
	}
	~ProdFx() { TheAttributeModifierStore = savedModifiers; }
	void order(const char *unit)
	{
		const ThingTemplate *t = w.get(unit);
		REQUIRE(t != nullptr);
		REQUIRE(queue->queueCreateUnit(t, -1, queue->requestUniqueUnitID(), -1, false, "", false));
	}
	int framesUntilDone(int limit)
	{
		for (int i = 1; i <= limit; ++i)
		{
			frames(1);
			if (queue->getProductionCount() == 0)
			{
				return i;
			}
		}
		return -1;
	}
};
} // namespace

TEST_CASE("economy editions: a PRODUCTION modifier speeds the progress in RotWK and shortens the total time in BFME2 (RW 0x8A1EBC / BFME2 0x89CDBC, 0x89E6D8)")
{
	for (GameEdition e : kEditions)
	{
		INFO("BFME2 " << isBfme2(e));
		{
			ProdFx f(e);
			REQUIRE(f.barracks->addAttributeModifier("FastWork", -1));
			f.order("Soldier"); // BuildTime 10 s = 50 frames
			f.frames(10);
			const ProductionEntry *p = f.queue->firstProduction();
			REQUIRE(p != nullptr);
			const float total = isBfme2(e) ? 33.0f : 50.0f; // BFME2: 50 / 1.5 = 33.33 -> 33
			const float done = isBfme2(e) ? 10.0f : 15.0f;
			CHECK(p->framesUnderConstruction == done);
			CHECK(p->percentPerFrame == SimMath::divf32(100.0f, total));
			CHECK(p->percentComplete == SimMath::mulf32(SimMath::divf32(done, total), 100.0f));
		}
		{
			ProdFx f(e);
			REQUIRE(f.barracks->addAttributeModifier("FastWork", -1));
			f.order("Soldier");
			CHECK(f.framesUntilDone(60) == (isBfme2(e) ? 33 : 34)); // RotWK: 34 * 1.5 = 51 is the first product of at least 50
		}
		{
			ProdFx f(e); // no modifier: the same in both
			f.order("Soldier");
			CHECK(f.framesUntilDone(60) == 50);
		}
	}
}

TEST_CASE("economy editions: a half finished entry keeps the producer in RotWK, in BFME2 a dozer goes in front of it (RW 0x8A0732 / BFME2 0x89CFEB)")
{
	for (GameEdition e : kEditions)
	{
		INFO("BFME2 " << isBfme2(e));
		ProdFx f(e);
		f.order("Squire"); // three of them (QuantityModifier), BuildTime 2 s = 10 frames; ExitDelay keeps the second waiting
		f.frames(12);
		const ProductionEntry *squires = f.queue->firstProduction();
		REQUIRE(squires != nullptr);
		REQUIRE(squires->quantityTotal == 3);
		REQUIRE(squires->quantityProduced == 1);
		f.order("Builder");
		const ProductionEntry *builder = f.queue->nextProduction(squires);
		REQUIRE(builder != nullptr);
		f.frames(5);
		CHECK(builder->framesUnderConstruction == (isBfme2(e) ? 5.0f : 0.0f));
	}
}

TEST_CASE("economy editions: an OBJECT upgrade's price stays on the producer in RotWK only (RW 0x8A1106 / BFME2 0x89D867)")
{
	for (GameEdition e : kEditions)
	{
		INFO("BFME2 " << isBfme2(e));
		ProdFx f(e);
		const std::uint32_t before = f.alice()->getMoney()->countMoney();
		REQUIRE(f.queue->queueUpgrade(f.upgradeCenter.findUpgrade("Upgrade_Walls")));
		CHECK(f.barracks->getUpgradeCostPaid() == (isBfme2(e) ? 0.0f : 300.0f));
		REQUIRE(f.queue->queueUpgrade(f.upgradeCenter.findUpgrade("Upgrade_Banners")));
		CHECK(f.barracks->getUpgradeCostPaid() == (isBfme2(e) ? 0.0f : 300.0f)); // a PLAYER upgrade never adds
		CHECK(f.alice()->getMoney()->countMoney() == before - 500);              // both games charge both
	}
}

namespace
{
const char kHeroIni[] =
	"Upgrade Upgrade_HeroClass\n  Type = OBJECT\nEnd\n"
	"Upgrade Upgrade_HeroBuild\n  Type = PLAYER\nEnd\n"
	"Upgrade Upgrade_HeroMap\n  Type = OBJECT\nEnd\n"
	"Object CreateAHero\n"
	"  KindOf = SELECTABLE INFANTRY HERO CREATE_A_HERO\n"
	"  BuildCost = 1000\n"
	"  BuildTime = 30.0\n"
	"  Body = RespawnBody ModuleTag_Body\n"
	"    MaxHealth = 500\n"
	"  End\n"
	"  Behavior = RespawnUpdate ModuleTag_Respawn\n"
	"    DeathAnim = DYING\n"
	"    DeathFX = None\n"
	"    RespawnAnim = LEVELED\n"
	"    RespawnAnimationTime = 2000\n"
	"    InitialSpawnAnim = EMOTION_CELEBRATING\n"
	"    InitialSpawnAnimationTime = 1000\n"
	"    RespawnRules = AutoSpawn:No Cost:900 Time:60000 Health:100%\n"
	"  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"End\n";

struct HeroGlobals
{
	ExperienceLevelSystem levels;
	CreateAHeroSystem heroes;
	ExperienceLevelSystem *const savedLevels = TheExperienceLevelSystem;
	CreateAHeroSystem *const savedHeroes = TheCreateAHeroSystem;
	HeroGlobals()
	{
		TheExperienceLevelSystem = &levels;
		TheCreateAHeroSystem = &heroes;
	}
	~HeroGlobals()
	{
		TheExperienceLevelSystem = savedLevels;
		TheCreateAHeroSystem = savedHeroes;
	}
};
} // namespace

TEST_CASE("economy editions: a Create-a-Hero pays for its powers and revives at a discount in RotWK only (RW 0x73C28F, 0x780F21 / BFME2 0x73A69A, 0x77EA7B)")
{
	for (GameEdition e : kEditions)
	{
		INFO("BFME2 " << isBfme2(e));
		HeroGlobals globals; // outlives the world
		ProdFx f(e);
		f.logic->settings().bodyThresholdsLoaded = true;
		f.logic->settings().unitDamagedThreshold = 0.7f;
		f.logic->settings().unitReallyDamagedThreshold = 0.35f;
		f.load(kHeroIni);
		f.load("CommandButton Command_TestPower\n  Command = SPECIAL_POWER\n  CreateAHeroUIMinimumLevel = 1\n  CreateAHeroUICostIfSelected = 250\nEnd\n");
		CreateAHeroClass cls;
		cls.upgradeName = "Upgrade_HeroClass";
		CreateAHeroSubClass sub;
		sub.upgradeName = cls.upgradeName;
		cls.subClasses.push_back(sub);
		globals.heroes.addClass(cls, nullptr);
		globals.heroes.canBuildUpgradeName = "Upgrade_HeroBuild";
		globals.heroes.mapModeUpgradeName = "Upgrade_HeroMap";
		globals.heroes.gameModeUpgradeName = "Upgrade_HeroClass";
		CreateAHeroHero record;
		record.uniqueID = "TestHero";
		record.powers[0].commandButton = "Command_TestPower";
		f.logic->createAHeroes().assign(*f.alice(), record);
		CHECK(CreateAHeroGame::powerCostOf(record) == 250); // both games know the powers' price (the builder screen shows it)
		const ThingTemplate *t = f.w.get("CreateAHero");
		REQUIRE(t != nullptr);
		CHECK(BuildAssistant::calcCostToBuild(*t, f.alice(), nullptr, -1) == (isBfme2(e) ? 1000 : 1250));
		// its death: RotWK 1250 * HeroRevivalDiscount 75 / 100 = 937 (unsigned division), BFME2 the RespawnRules cost
		Object *hero = f.make("CreateAHero", f.teamOf("Alice"));
		DamageInfo d;
		d.m_input.m_amount = 100000.0f;
		d.m_input.m_damageType = DAMAGE_UNRESISTABLE;
		hero->attemptDamage(d);
		REQUIRE(hero->isEffectivelyDead());
		REQUIRE(f.alice()->heroes().size() == 1);
		CHECK(f.alice()->heroes().records()[0].dead);
		CHECK(f.alice()->heroes().records()[0].cost == (isBfme2(e) ? 900 : 937));
	}
}

// ---- LivingWorldCampaign: AddPlayer and Tutorial ------------------------------------------------------------------------------------------------------
namespace
{
void parseLivingWorld(LivingWorld::LivingWorldStores &stores, const std::string &text)
{
	INIEnvironment env;
	stores.registerBlocks(env.blocks);
	INI ini(env);
	const std::vector<std::uint8_t> bytes(text.begin(), text.end());
	ini.loadMemory("campaign-test.ini", bytes, INI_LOAD_OVERWRITE);
}

const char kLivingWorldBase[] =
	"LivingWorldPlayerTemplate PlayerWest\n  Faction = FactionWest\nEnd\n"
	"LivingWorldPlayerTemplate PlayerEast\n  Faction = FactionEast\nEnd\n"
	"LivingWorldAITemplate CalmAI\nEnd\n"
	"LivingWorldRegionCampaign Realm\n  Region Home\n    MapName = \"MAP HOME\"\n  End\nEnd\n";

const char kScenarioBlock[] = "  Scenario\n    RegionCampaign = Realm\n  End\n";
} // namespace

TEST_CASE("campaign rows: AddPlayer keeps a player whose templates exist, with retail's defaults (RW 0x6E309A / BFME2 0x6E1D22)")
{
	LivingWorld::LivingWorldStores s;
	parseLivingWorld(s, kLivingWorldBase);
	parseLivingWorld(s,
		"LivingWorldCampaign Lesson\n"
		"  LocalPlayer = First\n"
		"  AddPlayer First\n    PlayerTemplate = PlayerWest\n    AITemplate = CalmAI\n    BaseRegion = Home\n    MP_SlotColorIndex = 3\n    TeamNumber = 1\n    LWHandicap = 20\n  End\n"
		"  AddPlayer Second\n    PlayerTemplate = PlayerEast\n    IsDumb = Yes\n  End\n"           // no AITemplate: a dumb player needs none
		"  AddPlayer NoSuchSide\n    PlayerTemplate = PlayerNorth\n    AITemplate = CalmAI\n  End\n" // left out (RW 0x6E3124)
		"  AddPlayer NoSuchMind\n    PlayerTemplate = PlayerEast\n    AITemplate = WildAI\n  End\n"  // left out (RW 0x6E313C)
		"  AddPlayer WrongCase\n    PlayerTemplate = playereast\n    AITemplate = CalmAI\n  End\n"   // exact names (RW 0x4065AA)
		"  AddPlayer First\n    PlayerTemplate = PlayerEast\n    AITemplate = CalmAI\n  End\n"       // the name is taken (RW 0x933D18)
		"  AddPlayer first\n    PlayerTemplate = PlayerEast\n    AITemplate = CalmAI\n  End\n"       // another name
		"End\n");
	const LivingWorld::Campaign *c = s.findCampaign("Lesson");
	REQUIRE(c != nullptr);
	CHECK(c->localPlayer == "First");
	REQUIRE(c->players.size() == 3);
	const LivingWorld::CampaignPlayer &first = c->players[0];
	CHECK(first.uniqueName == "First");
	CHECK(first.playerTemplate == "PlayerWest");
	CHECK(first.aiTemplate == "CalmAI");
	CHECK(first.baseRegion == "Home");
	CHECK(first.slotColorIndex == 3);
	CHECK(first.teamNumber == 1);
	CHECK(first.handicap == 20);
	CHECK_FALSE(first.isDumb);
	const LivingWorld::CampaignPlayer &second = c->players[1];
	CHECK(second.uniqueName == "Second");
	CHECK(second.aiTemplate.empty());
	CHECK(second.baseRegion.empty());
	CHECK(second.slotColorIndex == 0); // the constructor RW 0x6E2229 / BFME2 0x6E0EF7
	CHECK(second.teamNumber == -1);
	CHECK(second.handicap == 0);
	CHECK(second.isDumb);
	CHECK(c->players[2].uniqueName == "first");
	// a player without a name is retail's error
	std::string message;
	try
	{
		parseLivingWorld(s, "LivingWorldCampaign Nameless\n  AddPlayer\n  End\nEnd\n");
	}
	catch (const INIException &ex)
	{
		message = ex.what();
	}
	CHECK(message.find("ParseLivingWorldPlayer::No name specified.") == 0);
}

TEST_CASE("campaign rows: the Tutorial block is read whole (RW 0x7FAA42 / BFME2 0x7F9258), and a campaign with one is no scenario (RW 0x7B9551 / BFME2 0x7B8B2A)")
{
	LivingWorld::LivingWorldStores s;
	parseLivingWorld(s, kLivingWorldBase);
	parseLivingWorld(s, std::string("LivingWorldCampaign Lesson\n") + kScenarioBlock +
							"  Tutorial\n"
							"    Turn 1\n"
							"      Phase Planning\n"
							"        Session\n"
							"          Audio = Lesson01\n"
							"          Text = LW:Lesson01\n"
							"          ClearPreviousText = Yes\n"
							"          TaskAfterAudio\n"
							"            Task = MoveHeroArmyToRegion\n"
							"            Params = HeroArmy Home\n"
							"            Text = LW:Task01\n"
							"          End\n"
							"        End\n"
							"        Session\n"
							"        End\n"
							"      End\n"
							"      Phase Complete\n"
							"      End\n"
							"    End\n"
							"    Turn 2\n"
							"    End\n"
							"  End\n"
							"End\n"
							"LivingWorldCampaign Open\n" + kScenarioBlock + "End\n"
							"LivingWorldCampaign Scripted\n  IsScriptedCampaign = Yes\n" + kScenarioBlock + "End\n"
							"LivingWorldCampaign Bare\nEnd\n");
	const LivingWorld::Campaign *c = s.findCampaign("Lesson");
	REQUIRE(c != nullptr);
	REQUIRE(c->tutorial != nullptr);
	REQUIRE(c->tutorial->turns.size() == 2);
	const LivingWorld::TutorialTurn &turn = c->tutorial->turns[0];
	CHECK(turn.turn == 1);
	REQUIRE(turn.phases.size() == 2);
	CHECK(std::string(LivingWorld::tutorialPhaseNames()[turn.phases[0].phase]) == "Planning");
	CHECK(std::string(LivingWorld::tutorialPhaseNames()[turn.phases[1].phase]) == "Complete");
	REQUIRE(turn.phases[0].sessions.size() == 2);
	const LivingWorld::TutorialSession &session = turn.phases[0].sessions[0];
	CHECK(session.audio == "Lesson01");
	CHECK(session.text == "LW:Lesson01");
	CHECK(session.clearPreviousText);
	REQUIRE(session.task != nullptr);
	CHECK(std::string(LivingWorld::tutorialTaskNames()[session.task->task]) == "MoveHeroArmyToRegion");
	CHECK(session.task->params == std::vector<std::string>{ "HeroArmy", "Home" });
	CHECK(session.task->text == "LW:Task01");
	CHECK_FALSE(turn.phases[0].sessions[1].clearPreviousText);
	CHECK(turn.phases[0].sessions[1].task == nullptr);
	CHECK(c->tutorial->turns[1].turn == 2);
	CHECK(c->tutorial->turns[1].phases.empty());

	const std::vector<const LivingWorld::Campaign *> offered = s.scenarios();
	REQUIRE(offered.size() == 1);
	CHECK(offered[0]->name == "Open");

	// the port does not play it: the start is refused by name (S-7880)
	LivingWorld::LivingWorldLogic game(s, [](const std::string &) { return LivingWorld::UnitInfo(); });
	LivingWorld::GameSetup setup;
	setup.campaign = "Lesson";
	std::string error;
	CHECK_FALSE(game.start(setup, &error));
	CHECK(error.find("[S-7880]") == 0);
}

TEST_CASE("campaign rows retail: BFME2 1.06 loads RiskCampaign.ini whole: the tutorial's two players and four turns, and 43 scenarios to choose from")
{
	retailtest::Mount *mount = retailtest::bfme2Mount();
	if (!mount)
	{
		retailtest::printSkip("campaign rows retail");
		return;
	}
	REQUIRE_MESSAGE(mount->fs, mount->error);
	RetailObjectWorld world(*mount->fs);
	std::string error;
	REQUIRE_MESSAGE(world.load(&error), error);
	for (const SubsystemLoadReport::FileError &e : world.report().errors)
	{
		FAIL_CHECK(e.file << ": " << e.message);
	}
	const LivingWorld::LivingWorldStores &s = world.livingWorld();
	CHECK(s.scenarios().size() == 43);
	const LivingWorld::Campaign *c = s.findCampaign("WOTRTutorial");
	REQUIRE(c != nullptr);
	CHECK_FALSE(c->isSelectable());
	REQUIRE(c->players.size() == 2);
	CHECK(c->localPlayer == c->players[0].uniqueName);
	CHECK_FALSE(c->players[0].isDumb);
	CHECK(c->players[0].teamNumber == 0);
	CHECK(c->players[1].isDumb);
	CHECK(c->players[1].teamNumber == 1);
	REQUIRE(c->tutorial != nullptr);
	CHECK(c->tutorial->turns.size() == 4);
}

// ---- the field tables ---------------------------------------------------------------------------------------------------------------------------------
TEST_CASE("field tables: PreLandingEmotionAffectsAllies, the one row BFME2 1.06 has and RotWK 2.01 dropped, loads from BFME2 data and is an unknown field in RotWK's")
{
	const std::string object = "Object TestShot\n"
							   "  Behavior = BezierProjectileBehavior ModuleTag_Flight\n"
							   "    PreLandingEmotionAffectsAllies = No\n"
							   "  End\n"
							   "End\n";
	for (GameEdition e : kEditions)
	{
		INFO("BFME2 " << isBfme2(e));
		objtest::World w;
		// what makes data BFME2 1.06's (EditionData.h): its AwardSystem.ini and subsystem list without RotWK's expansion list
		initest::FileList files = { { "data\\ini\\awardsystem.ini", "" }, { "data\\ini\\default\\subsystemlegend.ini", "" } };
		if (!isBfme2(e))
		{
			files.push_back({ "data\\ini\\default\\subsystemlegendexpansion1.ini", "" });
		}
		w.fx.mount(files);
		LogicModules::registerAll(w.modules);
		const std::string error = w.load(object);
		if (isBfme2(e))
		{
			CHECK(error == "");
			CHECK(w.things.findTemplate("TestShot") != nullptr);
		}
		else
		{
			CHECK(error.find("PreLandingEmotionAffectsAllies") != std::string::npos);
		}
	}
}
