// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "CombatTestUtil.h"
#include "GameLogic/ObjectCreationList.h"

static void checkSummonFade(GameEdition edition)
{
	struct Events : ObjectClientHooks
	{
		std::vector<std::pair<ObjectID, unsigned>> in, out;
		void objectCreated(Object &) override {}
		void objectDestroyed(Object &) override {}
		void fadeIn(Object &o, UnsignedInt frames) override { in.emplace_back(o.getID(), frames); }
		void fadeOut(Object &o, UnsignedInt frames) override { out.emplace_back(o.getID(), frames); }
	} hooks;
	combattest::CombatWorld world(R"ini(
Object Visitor
 KindOf = INFANTRY SUMMONED
 Body = ActiveBody HP
  MaxHealth = 100
 End
 Behavior = SlowDeathBehavior Depart
  DeathTypes = NONE +FADED
  FadeDelay = 0
  FadeTime = 1000
  DestructionDelay = 1000
 End
End
)ini");
	world.logic->setEdition(edition);
	ObjectCreationListStore lists(world.w.keys);
	world.w.fx.env.blocks.registerBlock("ObjectCreationList", [&](INI *ini) { lists.parseObjectCreationListDefinition(ini); });
	const auto error = world.w.load(R"ini(
ObjectCreationList Arrival
 CreateObject
  ObjectNames = Visitor
  Count = 1
  FadeIn = Yes
  FadeTime = 4000
 End
End
)ini");
	REQUIRE_MESSAGE(error.empty(), error);
	const auto *list = lists.findObjectCreationList("Arrival");
	REQUIRE(list);
	auto *source = world.unit("Dummy", 'A', 300, 300);
	REQUIRE(source);
	auto *before = world.logic->clientHooks();
	world.logic->setClientHooks(&hooks);
	auto made = list->create(*world.logic, source, Coord3D{ 500, 500, 0 });
	REQUIRE(made.size() == 1u);
	const auto id = made.front()->getID();
	REQUIRE(hooks.in.size() == 1u);
	CHECK(hooks.in.front() == std::make_pair(id, 20u));
	CHECK(hooks.out.empty());
	made.front()->kill(DAMAGE_UNRESISTABLE, DEATH_FADED);
	world.frames(2);
	CHECK(world.byId(id) != nullptr);
	REQUIRE(hooks.out.size() == 1u);
	CHECK(hooks.out.front() == std::make_pair(id, 30u));
	world.frames(5);
	CHECK(world.byId(id) == nullptr);
	CHECK(hooks.out.size() == 1u);
	world.logic->setClientHooks(before);
}

TEST_CASE("Summoned units fade in with the OCL duration and fade out once in client frames")
{
	for (GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 })
	{
		CAPTURE(gameEditionName(edition));
		checkSummonFade(edition);
	}
}
