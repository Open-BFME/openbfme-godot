#include "doctest.h"

#include "GameClient/SummonPrewarm.h"

TEST_CASE("Summon prewarm follows the requested initial state and its texture swaps")
{
	W3DModelDrawModuleData draw;
	draw.m_conditionStates.resize(3);
	auto &normal = draw.m_conditionStates[0];
	normal.modelNames = { "Settled" };
	const int bit = ModelCondition::indexOf("JUST_BUILT");
	const int snow = ModelCondition::indexOf("SNOW");
	REQUIRE(bit != -1);
	REQUIRE(snow != -1);
	auto &winter = draw.m_conditionStates[1];
	winter.conditions.set(bit, true);
	winter.conditions.set(snow, true);
	winter.modelNames = { "Winter" };
	auto &initial = draw.m_conditionStates[2];
	initial.conditions.set(bit, true);
	initial.modelNames = { "Arriving" };
	initial.textures.emplace_back("A", "B");

	std::vector<std::string> seen;
	auto collect = [&](const std::string &name, const std::vector<TextureSwap> &swaps) {
		seen.push_back(name);
		for (const auto &swap : swaps) seen.push_back(swap.first + "->" + swap.second);
	};
	CHECK(visitSummonModels(draw, false, collect));
	CHECK(seen == std::vector<std::string>{ "Settled" });
	seen.clear();
	CHECK(visitSummonModels(draw, true, collect));
	CHECK(seen == std::vector<std::string>{ "Settled", "Arriving", "A->B" });

	// An invisible intermediary must still lead to its death lists.
	normal.modelNames = { "NONE" };
	seen.clear();
	CHECK_FALSE(visitSummonModels(draw, true, collect));
	CHECK(seen == std::vector<std::string>{ "Arriving", "A->B" });

	normal.modelNames = { "Settled" };
	draw.m_conditionStates.resize(1);
	seen.clear();
	CHECK(visitSummonModels(draw, true, collect));
	CHECK(seen == std::vector<std::string>{ "Settled" });
}
