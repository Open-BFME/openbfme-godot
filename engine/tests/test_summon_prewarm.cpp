#include "doctest.h"

#include "GameClient/SummonPrewarm.h"

TEST_CASE("Summon prewarm includes the first hero activation without requiring JUST_BUILT")
{
	W3DModelDrawModuleData draw;
	draw.m_conditionStates.resize(2);
	draw.m_conditionStates[0].modelNames = { "Base" };
	const int hero = ModelCondition::indexOf("HERO");
	REQUIRE(hero != -1);
	auto &active = draw.m_conditionStates[1];
	active.conditions.set(hero, true);
	active.modelNames = { "Activated" };
	active.textures.emplace_back("Before", "After");
	std::vector<std::string> seen;
	auto collect = [&](const std::string &name, const ModelConditionInfo &state) {
		seen.push_back(name);
		if (name == "Activated") CHECK(state.textures.size() == 1u);
	};
	CHECK(visitSummonModels(draw, false, collect));
	CHECK(seen == std::vector<std::string>{ "Base", "Activated" });
}

TEST_CASE("Summon prewarm visits BASE_BUILD attachments even when the mesh matches JUST_BUILT")
{
	W3DModelDrawModuleData draw;
	draw.m_conditionStates.resize(3);
	draw.m_conditionStates[0].modelNames = { "Settled" };
	const int initial = ModelCondition::indexOf("JUST_BUILT");
	const int build = ModelCondition::indexOf("BASE_BUILD");
	REQUIRE(initial != -1);
	REQUIRE(build != -1);
	draw.m_conditionStates[1].conditions.set(initial, true);
	draw.m_conditionStates[2].conditions.set(build, true);
	draw.m_conditionStates[1].modelNames = draw.m_conditionStates[2].modelNames = { "Rising" };
	std::vector<const ModelConditionInfo *> seen;
	auto collect = [&](const std::string &, const ModelConditionInfo &state) { seen.push_back(&state); };
	CHECK(visitSummonModels(draw, true, collect));
	CHECK(seen == std::vector<const ModelConditionInfo *>{ &draw.m_conditionStates[0], &draw.m_conditionStates[1], &draw.m_conditionStates[2] });
}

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
	auto collect = [&](const std::string &name, const ModelConditionInfo &state) {
		seen.push_back(name);
		for (const auto &swap : state.textures) seen.push_back(swap.first + "->" + swap.second);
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
