#include "doctest.h"
#include "RetailTestMount.h"

#include "GameClient/ConstructionLighting.h"
#include "GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.h"

TEST_CASE("Construction lighting pairs only JUST_BUILT with its settled model")
{
	W3DModelDrawModuleData draw;
	draw.m_conditionStates.resize(3);
	draw.m_conditionStates[0].modelNames = { "Base" };
	const int built = ModelCondition::indexOf("JUST_BUILT");
	const int snow = ModelCondition::indexOf("SNOW");
	REQUIRE(built != -1);
	REQUIRE(snow != -1);
	auto &winter = draw.m_conditionStates[1];
	winter.conditions.set(snow, true);
	winter.modelNames = { "Winter" };
	auto &initial = draw.m_conditionStates[2];
	initial.conditions.set(built, true);
	initial.modelNames = { "Split" };
	CHECK(ConstructionLighting::settledModel(draw, &winter).empty());
	CHECK(ConstructionLighting::settledModel(draw, &initial) == "base");
	auto flags = initial.conditions;
	flags.set(snow, true);
	CHECK(ConstructionLighting::settledModel(draw, &initial, flags) == "winter");
	CHECK(flags.test(built));
	initial.conditions.set(snow, true);
	CHECK(ConstructionLighting::settledModel(draw, &initial) == "winter");
	initial.modelNames = { "Winter" };
	CHECK(ConstructionLighting::settledModel(draw, &initial).empty());
}

TEST_CASE("Retail split barricade matches its completed lighting without changing the mesh")
{
	for (auto *mount : { retailtest::pureMount(), retailtest::bfme2Mount() })
	{
		if (!mount)
		{
			retailtest::printSkip("barricade construction lighting");
			continue;
		}
		REQUIRE_MESSAGE(mount->error.empty(), mount->error);
		ArchiveW3DFileSource source(*mount->fs);
		WW3DAssetManager assets(source);
		std::string error;
		const auto *split = assets.Create_Render_Obj("MBBarcade_A", &error);
		REQUIRE_MESSAGE(split, error);
		const auto *normal = assets.Create_Render_Obj("MBBarcade", &error);
		REQUIRE_MESSAGE(normal, error);
		REQUIRE(split->SubObjects.size() == 4u);
		REQUIRE(normal->SubObjects.size() == 1u);
		const auto *ref = ConstructionLighting::reference(*split, *normal);
		REQUIRE(ref != nullptr);
		CHECK(ref == normal->SubObjects.front().Mesh);
		CHECK(ConstructionLighting::reference(*normal, *normal) == nullptr);
		const auto &lit = ref->ShaderMaterials.front();
		for (const auto &part : split->SubObjects)
		{
			auto material = part.Mesh->ShaderMaterials.front();
			CHECK(ConstructionLighting::matches(material, lit));
			for (auto &p : material.Properties)
			{
				if (p.Name == "DiffuseTexture") p.StringValue = "Different.tga";
			}
			CHECK_FALSE(ConstructionLighting::matches(material, lit));
		}
	}
}
