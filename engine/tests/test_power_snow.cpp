// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "MoveTestUtil.h"
#include "GameClient/LogicSnapshot.h"
#include "GameLogic/AttributeModifiers.h"

TEST_CASE("A temporary spell snow overlay only appears on a clear Enhanced map")
{
	movetest::MoveWorld world;
	AttributeModifierStore lists;
	lists.registerBlock(world.w.fx.env.blocks);
	struct RestoreStore
	{
		AttributeModifierStore *previous = TheAttributeModifierStore;
		~RestoreStore() { TheAttributeModifierStore = previous; }
	} restore;
	TheAttributeModifierStore = &lists;
	const std::string error = world.w.load(R"ini(
Object WinterTarget
 KindOf = SELECTABLE STRUCTURE
 Body = ActiveBody ModuleTag_Body
  MaxHealth = 1000
 End
 Behavior = AttributeModifierPoolUpdate ModuleTag_Pool
 End
End
ModifierList WinterSpell
 Category = SPELL
 Duration = 1000
 Modifier = SPEED 10%
 ModelCondition = SNOW
End
ModifierList WinterBuff
 Category = BUFF
 Duration = 1000
 Modifier = SPEED 10%
 ModelCondition = SNOW
End
)ini");
	REQUIRE_MESSAGE(error.empty(), error);
	world.buildMap();
	auto *unit = world.spawn("WinterTarget", 300.0f, 300.0f);
	REQUIRE(unit);
	auto snowy = [&]() {
		const auto snap = LogicSnapshot::build(*world.logic, nullptr, false, 0);
		const auto *entry = snap->find(unit->getID());
		REQUIRE(entry);
		return entry->powerSnow;
	};
	world.logic->setSimulationProfile(SimulationProfile::Uber);
	CHECK_FALSE(snowy());
	SUBCASE("Spell")
	{
		REQUIRE(unit->addAttributeModifier("WinterSpell", -1));
		// At frame 0 even a default category is still suppressed (frame <= disabledUntil).
		CHECK_FALSE(snowy());
		world.logic->runLogicFrame();
		CHECK(snowy());
		world.logic->settings().snowy = true;
		CHECK_FALSE(snowy());
		world.logic->settings().snowy = false;
		world.logic->setSimulationProfile(SimulationProfile::Faithful);
		CHECK_FALSE(snowy());
		world.logic->setSimulationProfile(SimulationProfile::Uber);
		unit->removeAttributeModifier("WinterSpell");
		CHECK_FALSE(snowy());
	}
	SUBCASE("Other modifiers")
	{
		REQUIRE(unit->addAttributeModifier("WinterBuff", -1));
		world.logic->runLogicFrame();
		CHECK_FALSE(snowy());
	}
}
