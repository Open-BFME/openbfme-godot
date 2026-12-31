// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "GameClient/PalantirCommandUI.h"

TEST_CASE("Palantir compares timer and rank progress against the first selected object")
{
	using PalantirCommandUI::RankInfo;
	// Staggered lifetimes of 225 ticks with five ticks between spawns.
	const RankInfo first{ 1, 0, 212.0f / 225.0f };
	const RankInfo last{ 1, 0, 207.0f / 225.0f };
	CHECK(first.matchesSelection(last));
	CHECK(last.matchesSelection(first));
	CHECK_FALSE(first.matchesSelection({ 1, 0, 197.0f / 300.0f }));
	CHECK_FALSE(first.matchesSelection({ 0, 0, first.progress }));

	const RankInfo rank{ 0, 2, 0.0f };
	CHECK(rank.matchesSelection({ 0, 2, 0.099f }));
	CHECK_FALSE(rank.matchesSelection({ 0, 2, 0.1f }));
	CHECK_FALSE(rank.matchesSelection({ 0, 3, 0.0f }));
}
