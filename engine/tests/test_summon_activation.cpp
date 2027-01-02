// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "GameClient/SummonPrewarm.h"

TEST_CASE("Summon activation prewarm follows both hero phases and skips unrelated states")
{
	AnimationStateInfo state;
	auto set = [&](const char *name, bool value) {
		const int bit = ModelCondition::indexOf(name);
		REQUIRE(bit != -1);
		state.conditions.set(bit, value);
	};
	CHECK_FALSE(summonActivationAnimation(state));
	set("PACKING_TYPE_1", true);
	set("UNPACKING", true);
	CHECK_FALSE(summonActivationAnimation(state));
	set("WEAPONSET_HERO_MODE", true);
	CHECK(summonActivationAnimation(state));
	set("UNPACKING", false);
	CHECK_FALSE(summonActivationAnimation(state));
	set("WEAPONSET_HERO_MODE", false);
	set("PACKING", true);
	CHECK_FALSE(summonActivationAnimation(state));
	set("HERO", true);
	CHECK(summonActivationAnimation(state));
	set("PACKING", false);
	CHECK_FALSE(summonActivationAnimation(state));
}
