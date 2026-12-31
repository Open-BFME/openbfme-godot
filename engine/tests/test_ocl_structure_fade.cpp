// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "CombatTestUtil.h"
#include "GameLogic/ObjectCreationList.h"

namespace
{
struct StructureFadeHooks : ObjectClientHooks
{
	std::vector<std::pair<ObjectID, UnsignedInt>> fades;
	void objectCreated(Object &) override {}
	void objectDestroyed(Object &) override {}
	void fadeIn(Object &obj, UnsignedInt frames) override { fades.emplace_back(obj.getID(), frames); }
};
}

TEST_CASE("OCL fades single drawables once and respects disabled and combined fade settings")
{
	for (GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 })
	{
		CAPTURE(gameEditionName(edition));
		StructureFadeHooks hooks;
		combattest::CombatWorld w("Object TestSummonedTower\n"
			"  KindOf = STRUCTURE IMMOBILE\n"
			"  Body = ActiveBody BodyTag\n"
			"    MaxHealth = 500\n"
			"  End\nEnd\n");
		w.logic->setEdition(edition);
		Object *source = w.unit("Dummy", 'A', 100, 100);
		REQUIRE(source);
		auto *before = w.logic->clientHooks();
		w.logic->setClientHooks(&hooks);
		auto spawn = [&](const char *name, float x, bool fadeIn, unsigned frames, bool fadeOut) {
			ObjectCreationList list;
			auto &n = list.m_nuggets.emplace_back();
			n.objectNames.push_back(name);
			n.fadeIn = fadeIn;
			n.fadeTime = frames;
			n.fadeOut = fadeOut;
			const auto made = list.create(*w.logic, source, Coord3D{ x, 200, 0 });
			REQUIRE(made.size() == 1);
			return made.front()->getID();
		};
		const auto tower = spawn("TestSummonedTower", 200, true, 10, false);
		spawn("TestSummonedTower", 300, true, 0, false);
		spawn("TestSummonedTower", 400, false, 10, false);
		spawn("TestSummonedTower", 500, true, 10, true);
		const auto unit = spawn("Dummy", 600, true, 10, false);
		w.logic->setClientHooks(before);
		REQUIRE(hooks.fades.size() == 2);
		CHECK(hooks.fades.front().first == tower);
		CHECK(hooks.fades.front().second == 10u);
		CHECK(hooks.fades.back() == std::make_pair(unit, 10u));
	}
}
