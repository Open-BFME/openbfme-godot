// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "GodotDevice/GodotPrewarmPolicy.h"

TEST_CASE("prewarm: a production building reaches soldiers and banners once alongside roster heroes")
{
	enum Model { Builder, Barracks, Battalion, Soldier, Banner, Hero, Prop };
	std::set<Model> defaults{ Barracks, Hero };
	int visits = 0;
	prewarm::expandProduction(defaults, [&](Model model, const auto &add) {
		++visits;
		if (model == Barracks) { add(Battalion); add(Builder); }
		if (model == Builder) add(Barracks);
		if (model == Battalion) { add(Soldier); add(Banner); }
		if (model == Hero) add(Soldier);
	});
	CHECK(visits == 6);
	const std::set<Model> expected{ Builder, Barracks, Battalion, Soldier, Banner, Hero };
	CHECK(defaults == expected);
	CHECK(defaults.count(Prop) == 0);
}
