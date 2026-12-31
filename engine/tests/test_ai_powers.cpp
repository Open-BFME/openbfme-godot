// OpenBFME unit tests. GPL-3.0.
// AIPowers (Commander v2): on whom and when a hero uses the buttons that are his own. Synthetic heroes with one button each.

#include "doctest.h"

#include "CombatTestUtil.h"

#include "Common/Player.h"
#include "Common/SpecialPower.h"
#include "GameClient/ControlBarCommands.h"
#include "GameLogic/Module/AISpecialPowerUpdate.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/SkirmishAI/AIActuator.h"
#include "GameLogic/SkirmishAI/AICombatModel.h"
#include "GameLogic/SkirmishAI/AIKnowledge.h"
#include "GameLogic/SkirmishAI/AIPowers.h"
#include "GameLogic/SkirmishAI/AITactician.h"
#include "GameLogic/System/ShroudManager.h"

#include <list>
#include <string>
#include <vector>

namespace
{
// one hero for one power: the power's own lines, the button's options, and the data's hint
std::string hero(const std::string &name, const std::string &power, const std::string &options, const std::string &hint)
{
	return "SpecialPower Power" + name + "\n  ReloadTime = 60000\n" + power + "End\n" // 300 frames: 350 resources have to be hit
		"CommandButton Command_" + name + "\n  Command = SPECIAL_POWER\n  SpecialPower = Power" + name + "\n" + (options.empty() ? "" : "  Options = " + options + "\n") + "End\n"
		"CommandSet Set" + name + "\n  1 = Command_" + name + "\nEnd\n"
		"ChildObject " + name + " Swordsman\n  KindOf = +HERO\n  BuildCost = 1000\n  CommandSet = Set" + name + "\n"
		"  Behavior = SpecialPowerModule ModuleTag_Power\n    SpecialPowerTemplate = Power" + name + "\n  End\n"
		+ (hint.empty() ? "" : "  Behavior = AISpecialPowerUpdate ModuleTag_Hint\n    CommandButtonName = Command_" + name + "\n    SpecialPowerAIType = " + hint + "\n  End\n") + "End\n";
}

struct PowerWorld : combattest::CombatWorld
{
	ShroudManager shroud;
	CommandStore commands;
	SpecialPowerStore powers;
	CommandStore *const savedCommands = TheCommandStore;
	SpecialPowerStore *const savedPowers = TheSpecialPowerStore;
	AIKnowledge known;
	std::vector<GameMessage> sent; ///< of the powers: the last use
	std::list<AICombatModel::Squad> squads;
	AIPowers::Squads own, foes;

	explicit PowerWorld(float sight = 800.0f) : CombatWorld("ChildObject Company Swordsman\n  BuildCost = 200\nEnd\nChildObject Bowmen Archer\n  BuildCost = 200\nEnd\nChildObject Champion Swordsman\n  KindOf = +HERO\n  BuildCost = 1200\nEnd\n"), shroud(*logic)
	{
		shroud.init(40.0f, 1);
		shroud.setExtent(0.0f, 0.0f, 1000.0f, 1000.0f);
		shroud.attach();
		shroud.revealMapForPlayer(playerOf('A')->getPlayerIndex());
		shroud.revealCircle(500.0f, 500.0f, sight, 1u << playerOf('A')->getPlayerIndex(), true);
		TheCommandStore = &commands;
		TheSpecialPowerStore = &powers;
		commands.setThingFactory(&w.things);
		w.fx.env.blocks.registerBlock("CommandButton", [](INI *ini) { CommandStore::parseCommandButtonDefinitionGlobal(ini); });
		w.fx.env.blocks.registerBlock("CommandSet", [](INI *ini) { CommandStore::parseCommandSetDefinitionGlobal(ini); });
		w.fx.env.blocks.registerBlock("SpecialPower", [](INI *ini) { SpecialPowerStore::parseSpecialPowerDefinitionGlobal(ini); });
		SpecialPowerModules::registerAll(w.modules);
		AISpecialPowerUpdate::registerClass(w.modules);
		const std::string circle = "  RadiusCursorRadius = 100\n  MaxCastRange = 400\n";
		for (const std::string &ini : { hero("Storm", "  Enum = SPECIAL_ARROW_STORM\n" + circle, "NEED_TARGET_POS CONTEXTMODE_COMMAND", ""), hero("Teacher", "  Enum = SPECIAL_KINGS_FAVOR\n" + circle, "NEED_TARGET_POS CONTEXTMODE_COMMAND", "AI_SPECIAL_POWER_GIVEXP_AOE"),
				 hero("Healer", "  Enum = SPECIAL_ATHELAS\n" + circle, "", "AI_SPECIAL_POWER_HEAL_AOE"), hero("Fury", "  Enum = SPECIAL_GENERAL_TARGETLESS\n", "", "AI_SPECIAL_POWER_BASIC_SELF_BUFF"), hero("Striker", "  Enum = SPECIAL_AT_VISIBLE_OBJECT\n  MaxCastRange = 400\n", "NEED_TARGET_ENEMY_OBJECT", "AI_SPECIAL_POWER_ENEMY_TYPE_KILLER"), hero("Horseman", "  Enum = SPECIAL_GENERAL_TARGETLESS\n", "", "AI_SPECIAL_POWER_TOGGLE_MOUNTED") })
		{
			const std::string err = w.load(ini.c_str(), INI_LOAD_OVERWRITE, "powers.ini");
			REQUIRE_MESSAGE(err.empty(), err);
		}
	}
	~PowerWorld()
	{
		logic->reset();
		TheCommandStore = savedCommands;
		TheSpecialPowerStore = savedPowers;
	}
	void wound(Object &o, float left) { dynamic_cast<ActiveBody &>(*o.getBodyModule()).friend_setHealthRaw(o.getBodyModule()->getMaxHealth() * left); }
	// what `who` presses, with everybody on the map
	bool uses(const Object &who, int need = 1000)
	{
		logic->runLogicFrame();
		known.update(*logic, *playerOf('A'));
		squads.clear();
		own.clear();
		foes.clear();
		sent.clear();
		const AICombatModel::Squad *me = nullptr;
		for (const Object *o = logic->getFirstObject(); o; o = o->getNextObject())
		{
			const bool ours = o->getControllingPlayer() == playerOf('A');
			squads.push_back(AICombatModel::fromTestObject(*logic, *o));
			(ours ? own : foes).push_back(&squads.back());
			me = o == &who ? &squads.back() : me;
		}
		REQUIRE(me != nullptr);
		const AIActuator::Sink sink = [this](const GameMessage &m) {
			if (m.getType() == MSG_DO_SPECIAL_POWER || m.getType() == MSG_DO_SPECIAL_POWER_AT_LOCATION || m.getType() == MSG_DO_SPECIAL_POWER_AT_OBJECT)
			{
				sent.push_back(m);
			}
		};
		AIActuator hands(*logic, *playerOf('A'), known, sink); // it keeps the reference
		AIPowers::Tuning tuning;
		tuning.need = need;
		return AIPowers::use(*logic, known, who, *me, own, foes, tuning, hands) != AIPowers::Pressed::Nothing;
	}
	// where it comes down
	int atX() const { return sent.size() == 1 && sent[0].getType() == MSG_DO_SPECIAL_POWER_AT_LOCATION ? (int)sent[0].getArgument(1)->location.x : -1; }
};
} // namespace

TEST_CASE("ai powers: a storm comes down where most of the enemies stand together, and not on two of them")
{
	PowerWorld w;
	const Object &storm = *w.unit("Storm", 'A', 300, 500);
	w.unit("Company", 'B', 450, 500); // the nearest, alone
	CHECK_FALSE(w.uses(storm));
	w.unit("Company", 'B', 600, 500);
	CHECK_FALSE(w.uses(storm)); // out of the same circle
	w.unit("Company", 'B', 640, 500);
	REQUIRE(w.uses(storm)); // 400 resources in one circle
	CHECK(w.atX() == 600);
}

TEST_CASE("ai powers: nothing is hit beyond the range")
{
	PowerWorld w;
	const Object &storm = *w.unit("Storm", 'A', 100, 500);
	for (float x : { 700.0f, 720.0f, 740.0f })
	{
		w.unit("Company", 'B', x, 500);
	}
	CHECK_FALSE(w.uses(storm));
	CHECK(w.sent.empty());
}

TEST_CASE("ai powers: a blow for one is for the dearest one who is in sight")
{
	PowerWorld w(200.0f);
	const Object &striker = *w.unit("Striker", 'A', 500, 500);
	w.unit("Champion", 'B', 860, 500); // in the fog
	const ObjectID company = w.unit("Company", 'B', 560, 500)->getID();
	REQUIRE(w.uses(striker));
	REQUIRE(w.sent.size() == 1);
	CHECK(w.sent[0].getType() == MSG_DO_SPECIAL_POWER_AT_OBJECT);
	CHECK(w.sent[0].getArgument(1)->objectID == company);
	const ObjectID champion = w.unit("Champion", 'B', 620, 500)->getID();
	REQUIRE(w.uses(striker));
	REQUIRE(w.sent.size() == 1);
	CHECK(w.sent[0].getArgument(1)->objectID == champion);
}

TEST_CASE("ai powers: experience goes to the place where most of his own stand, without an enemy anywhere, and never to himself")
{
	PowerWorld w;
	const Object &teacher = *w.unit("Teacher", 'A', 500, 500);
	CHECK_FALSE(w.uses(teacher));
	w.unit("Company", 'A', 480, 300);
	CHECK_FALSE(w.uses(teacher));
	w.unit("Company", 'A', 700, 500);
	w.unit("Company", 'A', 720, 500);
	REQUIRE(w.uses(teacher));
	CHECK(w.atX() == 700);
}

TEST_CASE("ai powers: he heals when enough is wounded around him")
{
	PowerWorld w;
	const Object &healer = *w.unit("Healer", 'A', 500, 500);
	Object &champion = *w.unit("Champion", 'A', 540, 500);
	CHECK_FALSE(w.uses(healer));
	w.wound(champion, 0.5f);
	REQUIRE(w.uses(healer)); // 600 resources of him are gone
	REQUIRE(w.sent.size() == 1);
	CHECK(w.sent[0].getType() == MSG_DO_SPECIAL_POWER);
}

TEST_CASE("ai powers: rage is for a fight with enough of them, and with little life left for a smaller one")
{
	PowerWorld w;
	Object &fury = *w.unit("Fury", 'A', 500, 500);
	w.unit("Company", 'B', 560, 500);
	CHECK_FALSE(w.uses(fury));
	SUBCASE("two of them")
	{
		w.unit("Company", 'B', 580, 500);
		CHECK(w.uses(fury));
	}
	SUBCASE("the last stand")
	{
		w.wound(fury, 0.3f);
		CHECK(w.uses(fury));
	}
	SUBCASE("a plan that is less patient")
	{
		CHECK(w.uses(fury, 500));
	}
}

TEST_CASE("ai powers: nobody mounts")
{
	PowerWorld w;
	const Object &rider = *w.unit("Horseman", 'A', 500, 500);
	w.unit("Champion", 'B', 560, 500);
	CHECK_FALSE(w.uses(rider));
	CHECK(w.sent.empty());
}
