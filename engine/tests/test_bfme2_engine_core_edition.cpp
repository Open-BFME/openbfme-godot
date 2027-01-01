// OpenBFME unit tests: what the engine core does differently in BFME2 1.06 and RotWK 2.01 (GameLogic/CoreEditionRules.h, docs/EDITIONS.md "Engine core").
//
// Read in both game.dat files. Each test plays one scene three times: as BFME2 1.06, as RotWK 2.01, and on BFME1 data, which keeps RotWK's rules
// (docs/BFME1.md, S-5017):
//   * Object::defect takes the attack marks off the object in RotWK only (RW 0x69948B .. 0x6994FD; BFME2 0x698A97 returns before);
//   * a player's handicap also reaches ships in RotWK (RW 0x6940D2; BFME2 0x6938A4 ends with HERO);
//   * the score screen's favourite unit counts mines in RotWK (RW 0x9CD60C, 0x79E30C .. 0x79E31E; BFME2 0x6618FA, 0x79BE0F);
//   * a Create-a-Hero's powers end at the first empty slot in BFME2 (BFME2 0x8082F5, 0x807833; RW 0x80AB3F, 0x80A0D5), and its levels are listed in another order
//     (BFME2 0x808302; RW 0x80ABEC);
//   * three hero powers refuse a cell impassable to players in RotWK (RW 0x82E1BB; BFME2 0x81D7AB);
//   * a death by the instant damage type without a killer removes the body in RotWK (RW 0x889307; BFME2 0x886066);
//   * BFME2's random numbers are the carry chain's (BFME2 0x633EC3, 0x633F3A); RotWK's generator stays open (S-080).
// No game files are needed.

#include "doctest.h"
#include "CombatTestUtil.h"

#include "Common/GameEdition.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/RandomValue.h"
#include "Common/ScoreKeeper.h"
#include "Common/SpecialPower.h"
#include "Common/Team.h"
#include "GameClient/ControlBarCommands.h"
#include "GameClient/FXList.h"
#include "GameLogic/ActionManager.h"
#include "GameLogic/AttributeModifiers.h"
#include "GameLogic/CoreEditionRules.h"
#include "GameLogic/CreateAHeroSystem.h"
#include "GameLogic/Damage.h"
#include "GameLogic/Economy.h"
#include "GameLogic/ExperienceLevels.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/HeroAbilityModules.h"
#include "GameLogic/Module/SpecialAbilityModules.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/Object/AttributeModifierPool.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectFilter.h"
#include "GameLogic/System/ShroudManager.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace
{
constexpr GameEdition RW = GameEdition::RotWK201;
constexpr GameEdition B2 = GameEdition::BFME2_106;

// the three games a scene is played as. BFME1 data has RotWK's edition (GameEdition.h)
struct Game
{
	std::string name;
	GameEdition edition;
	bool bfme1;
	bool bfme2() const { return edition == B2; }
};
const Game kGames[] = { { "BFME2 1.06", B2, false }, { "RotWK 2.01", RW, false }, { "BFME1 data", RW, true } };

#define CORE_UNIT(name, kinds, extra)                                                                                                             \
	"Object " name "\n"                                                                                                                          \
	" KindOf = " kinds "\n"                                                                                                                      \
	" Geometry = CYLINDER\n GeometryMajorRadius = 8\n GeometryMinorRadius = 8\n GeometryHeight = 20\n"                                           \
	" Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\n" extra "End\n"

const char kCoreObjects[] =
	"SpecialPower CoreToggleMounted\n Enum = SPECIAL_TOGGLE_MOUNTED\n ReloadTime = 1000\nEnd\n"
	"SpecialPower CoreBalrogWings\n Enum = SPECIAL_BALROG_WINGS\n ReloadTime = 1000\nEnd\n"
	"SpecialPower CoreGimliLeap\n Enum = SPECIAL_GIMLI_LEAP\n ReloadTime = 1000\nEnd\n"
	"ModifierList HandicapPercent50\n Category = BUFF\n Modifier = HEALTH_MULT 50%\n Duration = 0\nEnd\n"
	CORE_UNIT("CoreShip", "SHIP SELECTABLE", " Behavior = AttributeModifierPoolUpdate PoolTag\n End\n")
	CORE_UNIT("CoreHero", "HERO SELECTABLE", " Behavior = AttributeModifierPoolUpdate PoolTag\n End\n")
	CORE_UNIT("CoreMine", "MINE SCORE", "")
	CORE_UNIT("CoreMachine", "MACHINE SCORE", "")
	CORE_UNIT("CoreLaidMachine", "MACHINE DEPLOYED_MINE SCORE", "")
	CORE_UNIT("CoreMonsterHorde", "MONSTER HORDE_MONSTER SCORE", "")
	CORE_UNIT("CoreCaster", "INFANTRY SELECTABLE HERO",
		" Behavior = AIUpdateInterface AiTag\n End\n"
		" Behavior = SpecialPowerModule MountTag\n  SpecialPowerTemplate = CoreToggleMounted\n End\n"
		" Behavior = SpecialPowerModule WingsTag\n  SpecialPowerTemplate = CoreBalrogWings\n End\n"
		" Behavior = SpecialPowerModule LeapTag\n  SpecialPowerTemplate = CoreGimliLeap\n End\n"
		" LocomotorSet\n  Locomotor = WalkerLoco\n  Condition = SET_NORMAL\n  Speed = 55\n End\n")
	CORE_UNIT("CoreWightFood", "INFANTRY SELECTABLE", " Behavior = DamageFilteredCreateObjectDie DieTag\n  DamageTypeTriggersInstantly = BECOME_UNDEAD\n End\n");

struct CoreWorld : combattest::CombatWorld
{
	SpecialPowerStore powers;
	SpecialPowerStore *savedPowers = TheSpecialPowerStore;
	FXListStore fxLists;
	FXListStore *savedFx = TheFXListStore;
	AttributeModifierStore modifiers;
	AttributeModifierStore *savedModifiers = TheAttributeModifierStore;
	std::unique_ptr<ShroudManager> shroud;

	explicit CoreWorld(const Game &game)
		: combattest::CombatWorld("", 100, game.bfme1)
	{
		logic->setEdition(game.edition);
		TheSpecialPowerStore = &powers;
		TheFXListStore = &fxLists;
		TheAttributeModifierStore = &modifiers;
		modifiers.registerBlock(w.fx.env.blocks);
		w.fx.env.blocks.registerBlock("FXList", [](INI *ini) { ParseFXListDefinitionGlobal(ini); });
		w.fx.env.blocks.registerBlock("SpecialPower", [](INI *ini) { SpecialPowerStore::parseSpecialPowerDefinitionGlobal(ini); });
		SpecialAbilityModules::registerAll(w.modules);
		SpecialPowerModules::registerAll(w.modules);
		HeroAbilityModules::registerAll(w.modules);
		const std::string err = w.load(kCoreObjects, INI_LOAD_OVERWRITE, "core.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		combat().setAutoAcquireEnabled(false);
	}
	~CoreWorld()
	{
		if (shroud)
		{
			shroud->detach();
		}
		logic->reset();
		TheSpecialPowerStore = savedPowers;
		TheFXListStore = savedFx;
		TheAttributeModifierStore = savedModifiers;
	}
	void revealMapTo(const Player &player)
	{
		shroud = std::make_unique<ShroudManager>(*logic);
		shroud->init(40.0f, 1);
		shroud->setExtent(0.0f, 0.0f, 1000.0f, 1000.0f);
		shroud->setLocalPlayer(player.getPlayerIndex(), {});
		shroud->attach();
		shroud->revealMapForPlayerPermanently(player.getPlayerIndex());
	}
};

// the marks Object::defect takes off in RotWK: three model conditions (RW 0x69948B ..) and five statuses (RW 0x6994D0 ..)
const int kAttackConditions[] = { 37, 38, 39 };
const unsigned kAttackStatuses[] = { 0x0D, 0x19, 0x16, 0x1B, 0x1C };
} // namespace

TEST_CASE("engine core: the edition rules answer BFME2's row for BFME2 1.06 and RotWK's for RotWK 2.01 (and so for BFME1 data)")
{
	using namespace CoreEditionRules;
	CHECK_FALSE(defectClearsAttackState(B2));
	CHECK_FALSE(handicapAppliesToShips(B2));
	CHECK_FALSE(favoriteUnitCountsMines(B2));
	CHECK(heroPowersEndAtFirstEmptySlot(B2));
	CHECK_FALSE(powerAvoidsCellsImpassableToPlayers(B2));
	CHECK_FALSE(instantDeathRemovesBodyWithoutKiller(B2));
	CHECK(logicRandomIsProven(B2, RandomAlgorithm::ZH_CarryChain));
	CHECK_FALSE(logicRandomIsProven(B2, RandomAlgorithm::RotWK_GameDat_LCG));

	CHECK(defectClearsAttackState(RW));
	CHECK(handicapAppliesToShips(RW));
	CHECK(favoriteUnitCountsMines(RW));
	CHECK_FALSE(heroPowersEndAtFirstEmptySlot(RW));
	CHECK(powerAvoidsCellsImpassableToPlayers(RW));
	CHECK(instantDeathRemovesBodyWithoutKiller(RW));
	CHECK_FALSE(logicRandomIsProven(RW, RandomAlgorithm::ZH_CarryChain));
	CHECK_FALSE(logicRandomIsProven(RW, RandomAlgorithm::RotWK_GameDat_LCG));
}

TEST_CASE("engine core: a unit that changes sides keeps its attack marks in BFME2 and loses them in RotWK (BFME2 0x698A97, RW 0x69948B .. 0x6994FD)")
{
	for (const Game &game : kGames)
	{
		CAPTURE(game.name);
		CoreWorld f(game);
		Object *hero = f.unit("Dummy", 'A', 105.0f, 405.0f);
		Object *unit = f.unit("Dummy", 'B', 105.0f, 105.0f);
		for (int bit : kAttackConditions)
		{
			unit->setModelConditionState(bit, true);
		}
		for (unsigned status : kAttackStatuses)
		{
			unit->setStatus(status, true);
		}
		unit->defect(hero, true);
		CHECK(unit->getControllingPlayer() == f.playerOf('A')); // the change of sides itself is the same
		for (int bit : kAttackConditions)
		{
			CAPTURE(bit);
			CHECK(unit->testModelCondition(bit) == game.bfme2());
		}
		for (unsigned status : kAttackStatuses)
		{
			CAPTURE(status);
			CHECK(unit->testStatus(status) == game.bfme2());
		}
	}
}

TEST_CASE("engine core: a player's handicap reaches heroes in both games and ships in RotWK only (RW 0x6940D2, BFME2 0x6938A4)")
{
	for (const Game &game : kGames)
	{
		CAPTURE(game.name);
		CoreWorld f(game);
		f.logic->economy().context().gameMode = EconomyContext::MODE_SKIRMISH; // RW 0x625456
		f.playerOf('A')->setHandicap(-50);
		const auto lists = [](Object *o) {
			const AttributeModifierPool *pool = dynamic_cast<const AttributeModifierPool *>(o->findModule("AttributeModifierPoolUpdate"));
			REQUIRE(pool != nullptr);
			return pool->listNames();
		};
		const std::vector<std::string> none, handicap{ "HandicapPercent50" };
		Object *hero = f.make("CoreHero", f.teamA());
		Object *ship = f.make("CoreShip", f.teamA());
		Object *other = f.make("CoreShip", f.teamB()); // no handicap
		CHECK(lists(hero) == handicap);
		CHECK(hero->getBodyModule()->getMaxHealth() == 50.0f);
		CHECK(lists(ship) == (game.bfme2() ? none : handicap));
		CHECK(ship->getBodyModule()->getMaxHealth() == (game.bfme2() ? 100.0f : 50.0f));
		CHECK(lists(other) == none);
		CHECK(other->getBodyModule()->getMaxHealth() == 100.0f);
	}
}

TEST_CASE("engine core: the favourite unit of the score screen counts mines in RotWK only, and leaves out laid mines and monster hordes there only (RW 0x79E30C .. 0x79E31E, BFME2 0x79BE0F)")
{
	// the unit a player has built more of than any other: `many` is made twice, `few` once
	const auto favourite = [](const Game &game, const char *many, const char *few) {
		CoreWorld f(game);
		f.logic->settings().objectsThatScore = std::make_shared<ObjectFilter>(ObjectFilter::all(KindOfMaskType{}));
		ScoreKeeper &score = f.playerOf('A')->getScoreKeeper();
		score.setCounting(true);
		f.make(many, f.teamA());
		f.make(many, f.teamA());
		f.make(few, f.teamA());
		return score.favoriteUnit(*f.logic);
	};
	for (const Game &game : kGames)
	{
		CAPTURE(game.name);
		CHECK(favourite(game, "CoreMine", "CoreMachine") == (game.bfme2() ? "CoreMachine" : "CoreMine"));
		CHECK(favourite(game, "CoreLaidMachine", "CoreMachine") == (game.bfme2() ? "CoreLaidMachine" : "CoreMachine"));
		CHECK(favourite(game, "CoreMonsterHorde", "CoreMachine") == (game.bfme2() ? "CoreMonsterHorde" : "CoreMachine"));
		CHECK(favourite(game, "CoreMachine", "CoreMine") == "CoreMachine"); // the same in both games
	}
}

namespace
{
// a Create-a-Hero with five levels and the stores its powers need. Command_P1 .. P5 unlock Upgrade_P1 .. P5 with a level; Command_Plain unlocks nothing
struct HeroScene
{
	// before the world: its objects read them until it is gone
	struct Globals
	{
		ExperienceLevelSystem *levels = TheExperienceLevelSystem;
		CreateAHeroSystem *cah = TheCreateAHeroSystem;
		CommandStore *commands = TheCommandStore;
		~Globals()
		{
			TheExperienceLevelSystem = levels;
			TheCreateAHeroSystem = cah;
			TheCommandStore = commands;
		}
	} saved;
	ExperienceLevelSystem levels;
	CreateAHeroSystem cah;
	CommandStore commands;
	std::unique_ptr<CoreWorld> f;
	Object *hero = nullptr;

	// `slots`: the button of each power slot ("" = empty); slot i goes to command set slot i + 2 and is unlocked at rank i
	HeroScene(const Game &game, const std::vector<std::string> &slots)
	{
		TheExperienceLevelSystem = &levels;
		TheCreateAHeroSystem = &cah;
		TheCommandStore = &commands;
		f = std::make_unique<CoreWorld>(game);
		commands.setThingFactory(&f->w.things);
		levels.registerBlocks(f->w.fx.env.blocks);
		f->w.fx.env.blocks.registerBlock("CommandButton", [](INI *ini) { CommandStore::parseCommandButtonDefinitionGlobal(ini); });
		f->w.fx.env.blocks.registerBlock("CommandSet", [](INI *ini) { CommandStore::parseCommandSetDefinitionGlobal(ini); });
		cah.canBuildUpgradeName = "Upgrade_CoreBuild";
		cah.mapModeUpgradeName = "Upgrade_CoreMap";
		cah.gameModeUpgradeName = "Upgrade_CoreGame";
		std::string text = "Upgrade Upgrade_CoreBuild\n Type = PLAYER\nEnd\nUpgrade Upgrade_CoreMap\n Type = OBJECT\nEnd\nUpgrade Upgrade_CoreGame\n Type = OBJECT\nEnd\n"
						   "CommandButton Command_Plain\n Command = STOP\nEnd\n"
						   "CommandButton Command_Two\n Command = STOP\n Options = NEED_UPGRADE\n NeededUpgrade = Upgrade_P1 Upgrade_P2\nEnd\n"
						   "CommandButton Command_UpgradeOnly\n Command = STOP\n Options = NEED_UPGRADE\n Upgrade = Upgrade_P3\nEnd\n"
						   "Object CreateAHero\n KindOf = CREATE_A_HERO HERO\nEnd\n";
		for (int i = 1; i <= 5; ++i)
		{
			const std::string n = std::to_string(i);
			text += "Upgrade Upgrade_P" + n + "\n Type = OBJECT\nEnd\n";
			text += "CommandButton Command_P" + n + "\n Command = STOP\n Options = NEED_UPGRADE\n NeededUpgrade = Upgrade_P" + n + "\nEnd\n";
			text += "ExperienceLevel CreateAHeroLevel" + n + "\n TargetNames = CreateAHero\n RequiredExperience = " + std::to_string(i == 1 ? 1 : 100 * i) + "\n Rank = " + n + "\nEnd\n";
		}
		const std::string err = f->w.load(text, INI_LOAD_OVERWRITE, "hero.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		CreateAHeroClass cls;
		cls.upgradeName = "Upgrade_CoreGame";
		CreateAHeroSubClass sub;
		sub.upgradeName = cls.upgradeName;
		cls.subClasses.push_back(sub);
		cah.addClass(cls, nullptr);
		CreateAHeroHero record;
		record.uniqueID = "Core";
		for (size_t i = 0; i < slots.size(); ++i)
		{
			if (!slots[i].empty())
			{
				record.powers[i].commandButton = slots[i];
				record.powers[i].expLevel = (std::uint32_t)i;
				record.powers[i].buttonIndex = (std::uint32_t)i + 2u;
			}
		}
		f->logic->createAHeroes().assign(*f->playerOf('A'), record);
		hero = f->make("CreateAHero", f->teamA());
		REQUIRE(f->logic->createAHeroes().heroOfObject(hero->getID()) != nullptr);
	}
	~HeroScene() { f.reset(); }
	// the hero's own levels in the order the game walks them, each with the upgrades it gives: "1:Upgrade_P1 2 3 ..."
	std::string chain() const
	{
		std::string out;
		const std::vector<const ExperienceLevelTemplate *> *own = levels.levelsFor("CreateAHero_Core");
		REQUIRE(own != nullptr);
		for (const ExperienceLevelTemplate *l : *own)
		{
			const std::string head = "CreateAHeroLevel", tail = "_Core";
			REQUIRE(l->m_name.size() == head.size() + 1u + tail.size()); // CreateAHeroLevel<n>_Core
			REQUIRE(l->m_name.compare(0, head.size(), head) == 0);
			out += (out.empty() ? "" : " ") + l->m_name.substr(head.size(), 1);
			for (const UpgradeTemplate *u : l->m_upgrades)
			{
				out += ":" + u->getUpgradeName();
			}
		}
		return out;
	}
	// the buttons of the command set the hero has at `rank`: "slot:button ..."
	std::string buttonsAtRank(int rank)
	{
		f->logic->createAHeroes().buildCommandSet(*hero, rank);
		const CommandSet *set = commands.findCommandSet(hero->getCommandSetOverride());
		REQUIRE(set != nullptr);
		std::string out;
		for (int i = 0; i < CommandSet::MAX_BUTTONS; ++i)
		{
			if (const CommandButton *b = set->getCommandButton(i))
			{
				out += (out.empty() ? "" : " ") + std::to_string(i) + ":" + b->m_name;
			}
		}
		return out;
	}
};
} // namespace

TEST_CASE("engine core: a Create-a-Hero with an empty power slot: BFME2 neither unlocks nor shows the powers after it, RotWK skips the gap (BFME2 0x8082F5, 0x807833; RW 0x80AB3F, 0x80A0D5)")
{
	for (const Game &game : kGames)
	{
		CAPTURE(game.name);
		HeroScene s(game, { "Command_P1", "", "Command_P3" });
		if (game.bfme2())
		{
			CHECK(s.chain() == "1:Upgrade_P1 2 3 4 5");
			CHECK(s.buttonsAtRank(5) == "2:Command_P1");
		}
		else
		{
			CHECK(s.chain() == "1:Upgrade_P1 2 3:Upgrade_P3 4 5");
			CHECK(s.buttonsAtRank(5) == "2:Command_P1 4:Command_P3");
		}
	}
}

TEST_CASE("engine core: a Create-a-Hero's levels: BFME2 lists those with a power first, RotWK goes level by level; the last one counts for its bounty (BFME2 0x808302, 0x688940; RW 0x80ABEC, 0x689045)")
{
	for (const Game &game : kGames)
	{
		CAPTURE(game.name);
		// no gap, but the second power unlocks nothing
		HeroScene s(game, { "Command_P1", "Command_Plain", "Command_P3", "Command_P4", "Command_P5" });
		const ExperienceLevelTemplate *last = s.levels.lastLevel("CreateAHero_Core", true);
		REQUIRE(last != nullptr);
		if (game.bfme2())
		{
			CHECK(s.chain() == "1:Upgrade_P1 3:Upgrade_P3 4:Upgrade_P4 5:Upgrade_P5 2");
			CHECK(last->m_name == "CreateAHeroLevel2_Core");
		}
		else
		{
			CHECK(s.chain() == "1:Upgrade_P1 2 3:Upgrade_P3 4:Upgrade_P4 5:Upgrade_P5");
			CHECK(last->m_name == "CreateAHeroLevel5_Core");
		}
		// without a gap both games show every power
		CHECK(s.buttonsAtRank(5) == "2:Command_P1 3:Command_Plain 4:Command_P3 5:Command_P4 6:Command_P5");
	}
}

TEST_CASE("engine core: a Create-a-Hero's weapon toggle unlocks the one upgrade its button needs, in both games; two needed upgrades or the button's own Upgrade unlock nothing (RW 0x80A1D8 .. 0x80A1FF, BFME2 0x8078F0 .. 0x807917)")
{
	for (const Game &game : kGames)
	{
		CAPTURE(game.name);
		CHECK(HeroScene(game, { "Command_P4" }).chain() == "1:Upgrade_P4 2 3 4 5");
		CHECK(HeroScene(game, { "Command_Two" }).chain() == "1 2 3 4 5");
		CHECK(HeroScene(game, { "Command_UpgradeOnly" }).chain() == "1 2 3 4 5");
	}
}

TEST_CASE("engine core: mounting, the Balrog's wings and Gimli's leap refuse a cell impassable to players in RotWK only; a cliff in both games (RW 0x82E19A, 0x82E1BB; BFME2 0x81D7A0, 0x81D7AB)")
{
	for (const Game &game : kGames)
	{
		CAPTURE(game.name);
		CoreWorld f(game);
		const Coord3D open{ 305.0f, 305.0f, 0.0f }, noPlayers{ 405.0f, 305.0f, 0.0f }, cliff{ 505.0f, 305.0f, 0.0f };
		f.terrain.bit18.insert({ 40, 30 });
		f.terrain.cliff.insert({ 50, 30 });
		f.revealMapTo(*f.playerOf('A'));
		Object *caster = f.unit("CoreCaster", 'A', 205.0f, 205.0f);
		for (const char *name : { "CoreToggleMounted", "CoreBalrogWings", "CoreGimliLeap" })
		{
			CAPTURE(name);
			const SpecialPowerTemplate *power = f.powers.findSpecialPowerTemplate(name);
			REQUIRE(power != nullptr);
			CHECK(ActionManager::canDoSpecialPowerAtLocation(*caster, open, power, 0));
			CHECK(ActionManager::canDoSpecialPowerAtLocation(*caster, noPlayers, power, 0) == game.bfme2());
			CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, cliff, power, 0));
		}
	}
}

TEST_CASE("engine core: a death by the instant damage type whose killer is gone: RotWK removes the body, BFME2 leaves it (RW 0x889307 -> 0x88932F, BFME2 0x886066 -> 0x8860E2)")
{
	const auto hit = [](Object &victim, ObjectID source) {
		DamageInfo info;
		info.m_input.m_damageType = DAMAGE_UNRESISTABLE;
		info.m_input.m_damageSubType = 1; // BECOME_UNDEAD
		info.m_input.m_sourceID = source;
		info.m_input.m_amount = 1000.0f;
		info.m_input.m_kill = true;
		victim.attemptDamage(info);
	};
	for (const Game &game : kGames)
	{
		CAPTURE(game.name);
		CoreWorld f(game);
		Object *killer = f.unit("Dummy", 'B', 105.0f, 105.0f);
		const ObjectID orphan = f.unit("CoreWightFood", 'A', 305.0f, 305.0f)->getID();
		const ObjectID victim = f.unit("CoreWightFood", 'A', 405.0f, 305.0f)->getID();
		hit(*f.byId(orphan), INVALID_ID);
		hit(*f.byId(victim), killer->getID());
		f.frames(2);
		CHECK(f.byId(victim) == nullptr); // with its killer there: removed in both games
		if (game.bfme2())
		{
			REQUIRE(f.byId(orphan) != nullptr);
			CHECK(f.byId(orphan)->isEffectivelyDead());
		}
		else
		{
			CHECK(f.byId(orphan) == nullptr);
		}
	}
}

TEST_CASE("engine core: the logic random numbers of BFME2 1.06 (values from its own seedRandom 0x633F3A and randomValue 0x633EC3), and who still reports S-080")
{
	const auto draws = [](std::uint32_t seed) {
		GameLogicRandom random(RandomAlgorithm::ZH_CarryChain);
		random.seedRandom(seed);
		std::array<std::uint32_t, 6> out{};
		for (std::uint32_t &v : out)
		{
			v = random.randomValue();
		}
		return out;
	};
	// pin: the two functions of the clean BFME2 1.06 game.dat, run instruction by instruction
	CHECK(draws(0u) == std::array<std::uint32_t, 6>{ 0x559a51edu, 0x274ea7f5u, 0xe827f7e0u, 0x76b65632u, 0x7f1b3febu, 0xeae8d5eeu });
	CHECK(draws(0x12345678u) == std::array<std::uint32_t, 6>{ 0xc2d458bdu, 0xa599bfceu, 0xe39ae223u, 0x6c78e547u, 0x6aa05e13u, 0xc55ce28du });

	const auto count = [](const GameLogic &logic, const std::string &stop) {
		size_t n = 0;
		for (const std::string &s : logic.report().stops)
		{
			n += s.rfind(stop, 0) == 0 ? 1u : 0u;
		}
		return n;
	};
	for (const Game &game : kGames)
	{
		CAPTURE(game.name);
		CoreWorld f(game);
		CHECK(count(*f.logic, "[S-080] logic RNG (ZH carry chain selected explicitly)") == (game.bfme2() ? 0u : 1u));
		// the same numbers in every game: no game changes its generator here
		f.logic->random().seedRandom(0u);
		CHECK(f.logic->random().randomValue() == 0x559a51edu);
	}
	// the other generator is not BFME2's: a BFME2 game that is given it says so
	logictest::LogicWorld other(RandomAlgorithm::RotWK_GameDat_LCG);
	other.logic->setEdition(B2);
	CHECK(count(*other.logic, "[S-080] logic RNG (RotWK game.dat LCG selected explicitly)") == 1u);
}

TEST_CASE("engine core: the team pool size is a named stop in every game, the fifth War of the Ring lobby rule in BFME2 (S-7960, S-7961)")
{
	for (const Game &game : kGames)
	{
		CAPTURE(game.name);
		CoreWorld f(game);
		size_t pool = 0, lobby = 0;
		for (const std::string &s : f.logic->report().stops)
		{
			pool += s.rfind("[S-7960] ", 0) == 0 ? 1u : 0u;
			lobby += s.rfind("[S-7961] ", 0) == 0 ? 1u : 0u;
		}
		CHECK(pool == 1u);
		CHECK(lobby == (game.bfme2() ? 1u : 0u));
	}
}
