// OpenBFME. GPL-3.0.
#include <ostream>
#include "doctest.h"
#include "Common/StateHash.h"
#include "GameClient/TerrainTaintView.h"
#include "GameClient/FireSetting.h"
#include "GameLogic/System/VisionSettings.h"

TEST_CASE("Terrain taint: snapshot follows paint, overpaint, owner clear and grid reset")
{
	TaintManager grid;
	grid.setExtents({ -40, 20, 0, 80, 100, 0 }, 40);
	CHECK(captureTerrainTaint(grid, nullptr) == nullptr);
	grid.changeTaintLevel(1, 1, 0, 0, true, 17);
	const auto land = captureTerrainTaint(grid, nullptr);
	REQUIRE(land != nullptr);
	CHECK(land->originX == -40.0f);
	CHECK(land->originY == 20.0f);
	CHECK(land->cellSize == 40.0f);
	CHECK(land->countX == 3);
	CHECK(land->countY == 2);
	const std::vector<std::uint8_t> expected{128, 128, 128, 128, 0, 128};
	CHECK(land->values == expected);
	grid.changeTaintLevel(1, 1, 0, 0, true, 17);
	CHECK(captureTerrainTaint(grid, land) == land);

	grid.changeTaintLevel(1, 1, 0, 255, true, 21);
	const auto wood = captureTerrainTaint(grid, land);
	REQUIRE(wood != nullptr);
	StateHasher before;
	grid.crc(before);
	CHECK(wood->values.at(4) == 255);
	CHECK(land->values == expected);
	std::vector<std::uint32_t> mask;
	int w, h;
	W3DTaintMask::build(*wood, FireSetting{}, 0, mask, w, h);
	CHECK(w == 5);
	CHECK(h == 4);
	CHECK(mask.at(0) == 0u);
	CHECK(mask.at(11) == 0x80FFFFFFu);
	CHECK(mask.at(12) == 0xFFFFFFFFu);
	W3DTaintMask::build(*land, FireSetting{}, 0, mask, w, h);
	CHECK(mask.at(12) == 0x00FFFFFFu);

	grid.changeTaintLevel(1, 1, 0, 128, true, 17);
	CHECK(captureTerrainTaint(grid, wood) == wood);
	grid.changeTaintLevel(1, 1, 0, 128, true, 21);
	CHECK(captureTerrainTaint(grid, wood) == nullptr);
	grid.changeTaintLevel(1, 1, 0, 255, true, 21);
	StateHasher restored;
	grid.crc(restored);
	CHECK(before.value() == restored.value()); // display revisions must never enter the lockstep hash
	CHECK(captureTerrainTaint(grid, wood) != wood);
	grid.neutralize();
	CHECK(captureTerrainTaint(grid, wood) == nullptr);
}

TEST_CASE("Terrain taint: read both shader tiers' display settings from GameData")
{
	VisionSettings settings;
	std::string error;
	const std::string gameData =
		"GameData\n PartitionCellSize = 40\n UnlookPersistDuration = 1\n ShroudColor = R:255 G:255 B:255\n FogAlpha = 127\n"
		" ShroudAlpha = 0\n StealthFriendlyOpacity = 50%\n TaintOn = Yes\n TaintAlpha = 43\n"
		" TaintColor = R:255 G:0 B:0\n ElvenWoodColor = R:0 G:255 B:0\nEnd\n";
	const std::string multiplayer = "MultiplayerSettings\n UseShroud = No\nEnd\n";
	for (const char *field : { "TaintOn", "TaintAlpha", "TaintColor", "ElvenWoodColor" })
	{
		auto incomplete = gameData;
		const auto start = incomplete.find(field);
		REQUIRE(start != std::string::npos);
		incomplete.erase(start, incomplete.find('\n', start) - start);
		CHECK_FALSE(VisionSettings::scan(incomplete, multiplayer, settings, &error));
		CHECK(error == std::string("vision settings: missing GameData ") + field);
	}
	REQUIRE_MESSAGE(VisionSettings::scan(gameData, multiplayer, settings, &error), error);
	CHECK(settings.taintOn);
	CHECK(settings.taintAlpha == 43);
	CHECK(settings.taintColor.red == 1.0f);
	CHECK(settings.taintColor.green == 0.0f);
	CHECK(settings.elvenWoodColor.green == 1.0f);
	CHECK(settings.elvenWoodColor.red == 0.0f);
}
