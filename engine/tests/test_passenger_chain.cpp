// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "StealthArena.h"
#include "GameClient/ControlBarCommands.h"
#include "GameLogic/Object/Contain/OpenContainRuntime.h"

TEST_CASE("Enhanced grab releases its passenger through the configured chained button")
{
	if (!hudtest::haveWorld("chained passenger release")) return;
	stealthtest::Arena a(hudtest::shared());
	a.logic.setSimulationProfile(SimulationProfile::Uber);
	Object *wolf = a.place("AngmarShadeWolf", 1, 600, 600);
	Object *soldier = a.place("GondorFighter", 0, 630, 600);
	REQUIRE(wolf);
	REQUIRE(soldier);
	a.run(5);
	const ObjectID id = soldier->getID();
	REQUIRE(TheCommandStore);
	const auto *button = TheCommandStore->findCommandButton("Command_SpecialAbilityShadeChomp");
	REQUIRE(button);
	wolf->doCommandButtonAtObject(button, soldier, CMD_FROM_AI, false);
	bool held = false;
	for (int i = 0; i < 30; ++i)
	{
		a.run(1);
		const Object *unit = a.logic.findObjectByID(id);
		if (unit && unit->getContainedBy() == wolf) held = true;
	}
	CHECK(held);
	CHECK(wolf->getContain()->getContainCount() == 0);
}
