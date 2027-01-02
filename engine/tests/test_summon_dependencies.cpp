// OpenBFME. GPL-3.0.
#include "doctest.h"

#include "GameClient/SummonDependencies.h"
#include "CombatTestUtil.h"

TEST_CASE("Summon dependencies follow timed eggs, horde payloads, variants and flood members without duplicates")
{
	combattest::CombatWorld world;
	SpellEffectModules::registerAll(world.w.modules);
	ObjectCreationListStore lists(world.w.keys);
	world.w.fx.env.blocks.registerBlock("ObjectCreationList", [&](INI *ini) { lists.parseObjectCreationListDefinition(ini); });
	auto *previous = TheObjectCreationListStore;
	TheObjectCreationListStore = &lists;
	const auto error = world.w.load(R"ini(
ObjectCreationList TestHatch
 CreateObject
  ObjectNames = TestGroup
  Count = 4
  UseJustBuiltFlag = Yes
 End
End
Object TestEgg
 Behavior = LifetimeUpdate Timer
  MinLifetime = 0
  MaxLifetime = 0
 End
 Behavior = SlowDeathBehavior Hatch
  FX = FINAL TestBurst
  OCL = FINAL TestHatch
 End
End
Object TestGroup
 Behavior = HordeContain Members
  Slots = 5
  InitialPayload = TestMember 5
 End
End
Object TestMember
 BuildVariations = TestVariant TestOther
End
Object TestVariant
 Behavior = FloodUpdate Flood
  FloodMember
   MemberTemplateName = TestWave
  End
  FloodMember
   MemberTemplateName = TestWave
  End
 End
End
Object TestOther
 BuildVariations = TestMember
End
Object TestWave
End
Object TestInvisible
 Behavior = SlowDeathBehavior Hatch
  OCL = MIDPOINT TestHatch
 End
End
)ini");
	TheObjectCreationListStore = previous;
	REQUIRE_MESSAGE(error.empty(), error);
	std::vector<std::string> names, effects;
	auto object = [&](const ThingTemplate &thing, bool built) { names.push_back(thing.getName() + (built ? "+" : "")); };
	auto effect = [&](const std::string &name) { effects.push_back(name); };
	CHECK(visitSummonDependencies(world.w.things, lists, "TestEgg", false, object, effect));
	CHECK(names == std::vector<std::string>{ "TestEgg", "TestGroup+", "TestMember", "TestVariant", "TestOther", "TestWave" });
	CHECK(effects == std::vector<std::string>{ "TestBurst" });
	CHECK_FALSE(visitSummonDependencies(world.w.things, lists, "MissingTemplate", true, object, effect));
	CHECK(names.size() == 6u);
	names.clear();
	CHECK(visitSummonDependencies(world.w.things, lists, "TestInvisible", false, object, effect));
	CHECK(names == std::vector<std::string>{ "TestInvisible", "TestGroup+", "TestMember", "TestVariant", "TestOther", "TestWave" });
}

TEST_CASE("Summon dependencies expand the owner's castle layout once and report missing layouts")
{
	combattest::CombatWorld world;
	CastleModules::registerAll(world.w.modules);
	ObjectCreationListStore lists(world.w.keys);
	const auto error = world.w.load(R"ini(
Object Fort
 Behavior = CastleBehavior Unpack
  CastleToUnpackForFaction = SideA Missing
  CastleToUnpackForFaction = SideB Layout
  Summoned = Yes
 End
End
Object Keep
End
Object Pad
End
)ini");
	REQUIRE_MESSAGE(error.empty(), error);
	CastleTemplateStore layouts;
	CastleTemplate layout;
	layout.name = "Layout";
	for (const auto *name : { "Keep", "Pad", "Pad", "", "Fort" })
	{
		layout.entries.emplace_back();
		layout.entries.back().templateName = name;
	}
	layouts.add(std::move(layout));
	std::vector<std::string> names;
	auto object = [&](const ThingTemplate &thing, bool built) { names.push_back(thing.getName() + (built ? "+" : "")); };
	auto effect = [](const std::string &) {};
	CHECK(visitSummonDependencies(world.w.things, lists, "Fort", true, object, effect, &layouts, "SideB"));
	CHECK(names == std::vector<std::string>{ "Fort+", "Keep+", "Pad+" });
	names.clear();
	CHECK_FALSE(visitSummonDependencies(world.w.things, lists, "Fort", true, object, effect, &layouts, "SideA"));
	CHECK(names == std::vector<std::string>{ "Fort+" });
}

TEST_CASE("Summon dependencies bound mod graphs and report incomplete coverage")
{
	combattest::CombatWorld world;
	ObjectCreationListStore lists(world.w.keys);
	std::string ini;
	for (int i = 0; i < 65; ++i)
	{
		ini += "Object Node" + std::to_string(i) + "\n";
		if (i != 64) ini += " BuildVariations = Node" + std::to_string(i + 1) + "\n";
		ini += "End\n";
	}
	const auto error = world.w.load(ini);
	REQUIRE_MESSAGE(error.empty(), error);
	int count = 0;
	auto object = [&](const ThingTemplate &, bool built) {
		CHECK(built);
		++count;
	};
	CHECK_FALSE(visitSummonDependencies(world.w.things, lists, "Node0", true, object, [](const std::string &) {}));
	CHECK(count == 64);
}
