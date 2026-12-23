// OpenBFME unit tests. GPL-3.0.
// ReplaceObjectUpdate, both editions: the effect RW 0x8B6E38 / BFME2 0x8B2D28 and one replacement RW 0x8B6D10 / BFME2 0x8B2C00. The retail case SKIPs
// without the installs.

#include "doctest.h"

#include "CombatTestUtil.h"
#include "HudTestUtil.h"

#include "Common/SpecialPower.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/AI/AIEmotionStates.h"
#include "GameLogic/AI/AIStateMachine.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/ReplaceObjectUpdate.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Object/PartitionManager.h"

#include <cstdint>
#include <string>
#include <vector>

namespace
{
std::string casterINI(const char *name, const char *replacement)
{
	return std::string("Object ") + name +
		"\n KindOf = INFANTRY SELECTABLE HERO\n"
		" Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\n"
		" Behavior = AIUpdateInterface AITag\n End\n"
		" Behavior = SpecialPowerModule PowerTag\n  SpecialPowerTemplate = TestReplacePower\n  UpdateModuleStartsAttack = Yes\n End\n"
		" Behavior = ReplaceObjectUpdate ReplaceTag\n"
		"  SpecialPowerTemplate = TestReplacePower\n  UnpackTime = 200\n  PreparationTime = 200\n  PackTime = 200\n  StartAbilityRange = 200\n  IgnoreFacingCheck = Yes\n"
		"  ReplaceRadius = 30\n  Scatter = Yes\n"
		"  ReplaceObject\n   TargetObjectFilter = NONE +INFANTRY ENEMIES\n   ReplacementObjectName = " + replacement + "\n  End\n"
		" End\nEnd\n";
}

struct ReplaceWorld : combattest::CombatWorld
{
	SpecialPowerStore powers;
	SpecialPowerStore *previous = TheSpecialPowerStore;
	explicit ReplaceWorld(GameEdition edition = GameEdition::RotWK201)
	{
		TheSpecialPowerStore = &powers;
		logic->setEdition(edition);
		w.fx.env.blocks.registerBlock("SpecialPower", [](INI *ini) { SpecialPowerStore::parseSpecialPowerDefinitionGlobal(ini); });
		const std::string error = w.load("SpecialPower TestReplacePower\n Enum = SPECIAL_SCREECH\n ReloadTime = 30000\nEnd\n" + casterINI("TestReplaceCaster", "TestReplacement") +
			casterINI("TestReplaceCasterUnknown", "NoSuchReplacement") +
			"Object TestReplaceVictim\n KindOf = INFANTRY SELECTABLE\n Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\nEnd\n"
			"Object TestReplacement\n KindOf = INFANTRY SELECTABLE NO_COLLIDE\n Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\n"
			" Behavior = AIUpdateInterface AITag\n End\nEnd\n");
		REQUIRE_MESSAGE(error.empty(), error);
	}
	~ReplaceWorld() { TheSpecialPowerStore = previous; }
	void cast(Object &source, const Coord3D &at)
	{
		auto *power = dynamic_cast<ReplaceObjectUpdate *>(source.findModule("ReplaceObjectUpdate"));
		REQUIRE(power);
		power->initiateIntentToDoSpecialPower(power->abilityData()->m_specialPowerTemplate, nullptr, &at, 0, 0);
		frames(20);
		CHECK(power->abilitiesTriggered() == 1);
	}
	std::vector<Object *> replacements()
	{
		std::vector<Object *> out;
		PartitionFilterFn named([](Object &o) { return o.getTemplate()->getName() == "TestReplacement"; });
		for (const PartitionHit &h : logic->partition().iterateObjectsInRange(Coord3D{ 320, 300, 0 }, 200, FROM_CENTER_2D, { &named }, ITER_FASTEST))
		{
			out.push_back(h.object);
		}
		return out;
	}
};
} // namespace

TEST_CASE("replace object update: an enemy in ReplaceRadius becomes a neutral replacement told to flee; an ally and an enemy outside stay (both editions)")
{
	for (GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 })
	{
		CAPTURE((int)edition);
		ReplaceWorld w(edition);
		Object *source = w.unit("TestReplaceCaster", 'A', 300, 300);
		const ObjectID sourceID = source->getID();
		const ObjectID enemy = w.unit("TestReplaceVictim", 'B', 320, 300)->getID();
		const ObjectID outside = w.unit("TestReplaceVictim", 'B', 400, 300)->getID();
		const ObjectID ally = w.unit("TestReplaceVictim", 'A', 320, 310)->getID();
		w.cast(*source, Coord3D{ 320, 300, 0 });
		CHECK(w.byId(enemy) == nullptr);
		CHECK(w.byId(outside) != nullptr);
		CHECK(w.byId(ally) != nullptr);
		CHECK(w.byId(sourceID) == source);
		const std::vector<Object *> made = w.replacements();
		REQUIRE(made.size() == 1);
		CHECK(made[0]->getControllingPlayer() == w.players.getNeutralPlayer());
		CHECK(made[0]->getPosition()->x == 320.0f);
		CHECK(made[0]->getPosition()->y == 300.0f);
		// Scatter: AI command 0x2E (RW 0x66491A, ported in #716) clears the machine, records source as goalObject and enters AI_PANIC (state 20)
		AIUpdateInterface *ai = made[0]->getAIUpdateInterface();
		REQUIRE(ai);
		CHECK(ai->currentStateId() == (unsigned)AI_PANIC);
		CHECK(ai->stateMachine().goalObject() == source);
		CHECK(ai->lastCommandSource() == CMD_FROM_AI);
		CHECK(ai->unportedCommands().empty());
	}
}

TEST_CASE("replace object update: a replacement name no INI defines makes nothing and the victim goes all the same (RW 0x8B6D65 -> 0x8B6D9B)")
{
	ReplaceWorld w;
	Object *source = w.unit("TestReplaceCasterUnknown", 'A', 300, 300);
	const ObjectID enemy = w.unit("TestReplaceVictim", 'B', 320, 300)->getID();
	w.cast(*source, Coord3D{ 320, 300, 0 });
	CHECK(w.byId(enemy) == nullptr);
	CHECK(w.replacements().empty());
}

TEST_CASE("replace object update: xfer round-trips, loads the unported shell's version 1 block and refuses a later version")
{
	ReplaceWorld w;
	Object *source = w.unit("TestReplaceCaster", 'A', 300, 300);
	w.cast(*source, Coord3D{ 320, 300, 0 });
	auto *power = dynamic_cast<ReplaceObjectUpdate *>(source->findModule("ReplaceObjectUpdate"));
	REQUIRE(power);
	XferSave now;
	power->xfer(now);
	REQUIRE_FALSE(now.data().empty());
	CHECK((int)now.data().front() == 2);

	UnportedUpdateModule shell(source, nullptr, MODULEINTERFACE_UPDATE);
	XferSave old;
	shell.xfer(old);
	REQUIRE_FALSE(old.data().empty());
	CHECK((int)old.data().front() == 1);
	XferLoad oldLoad(old.data());
	power->xfer(oldLoad);
	CHECK(oldLoad.atEnd());
	CHECK(power->abilitiesTriggered() == 0);

	XferLoad load(now.data());
	power->xfer(load);
	CHECK(load.atEnd());
	CHECK(power->abilitiesTriggered() == 1);

	std::vector<std::uint8_t> later = now.data();
	later.front() = 3;
	XferLoad laterLoad(later);
	CHECK_THROWS_AS(power->xfer(laterLoad), XferException);
}

// createaheropowers.inc ModuleTag_WordOfPoultryUpdate_Level1 / _Level2
TEST_CASE("replace object update retail: the Create-A-Hero's two Word of Poultry modules read their nine replacement names, FX and Scatter")
{
	if (!hudtest::haveWorld("replace object update retail"))
	{
		return;
	}
	const auto context = hudtest::shared().world->enterContext();
	const ThingTemplate *t = hudtest::shared().world->things().findTemplate("CreateAHero");
	REQUIRE(t);
	std::vector<const ReplaceObjectUpdateModuleData *> found;
	for (const ThingTemplate::Nugget &n : t->getFinalOverride()->behaviorModules().nuggets())
	{
		if (n.name == "ReplaceObjectUpdate")
		{
			found.push_back(dynamic_cast<const ReplaceObjectUpdateModuleData *>(n.data.get()));
		}
	}
	REQUIRE(found.size() == 2);
	const std::vector<std::string> names{ "Chicken_Replacement", "Rabbit_Replacement", "Dog_Replacement", "Dog1_Replacement", "Racoon_Replacement", "Duck_Replacement",
		"Cow_Replacement", "Sheep_Replacement", "Crow_Replacement" };
	for (const ReplaceObjectUpdateModuleData *d : found)
	{
		REQUIRE(d);
		REQUIRE(d->m_entries.size() == 1);
		CHECK(d->m_entries[0].replacements == names);
		CHECK(d->m_replaceFX == "FX_CreateAHeroReplaceObject");
		CHECK(d->m_scatter);
	}
	// retail's list names one template the data lacks
	for (const std::string &n : names)
	{
		CAPTURE(n);
		CHECK((hudtest::shared().world->things().findTemplate(n) != nullptr) == (n != "Racoon_Replacement"));
	}
}
