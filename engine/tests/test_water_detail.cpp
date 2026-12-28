// OpenBFME unit tests. GPL-3.0.
// The Options menu's Water Detail (WaterLOD) reaches the standing water and the rivers (stops S-3402, S-035): the grid's cells, the material file, the
// effect's technique and a river's minimum level. The expected values follow from the binary's rules (BFME2 1.06: 0x483097, 0x708CA0 .. 0x708D0D,
// 0x55288F, 0x70C7BD, 0x500A33) applied by hand. No retail file is read.

#include "doctest.h"

#include "GameClient/GameLODManager.h"
#include "GameClient/OptionPreferences.h"
#include "GameClient/WaterGeometry.h"
#include "Libraries/WWVegas/WW3D2/fxtechnique.h"

#include <string>
#include <vector>

namespace
{
using Names = std::vector<std::string>;

// the techniques of the water effect, by level
const Names kTechniques = { "DefaultTechnique", "BumpSpecular", "DefaultTechnique_L", "BumpSpecular_L", "DepthOnly", "PCA_U", "PCA", "PCA_L", "PCA_M", "BumpSpecular_M" };

Names techniquesByLevel(const std::string &authored, const Names &techniques = kTechniques)
{
	Names out;
	for (int level = 0; level < 4; ++level)
	{
		out.push_back(FX_Technique_For_LOD(techniques, authored, level));
	}
	return out;
}

WaterGeometry::StandingGrid gridOf(float width, float height, int waterLOD)
{
	StandingWaterArea area;
	area.points = { { 0, 0 }, { width, 0 }, { width, height }, { 0, height } };
	WaterGeometry::StandingGrid grid;
	REQUIRE(WaterGeometry::buildStandingGrid(area, {}, [](float, float) { return 0.0f; }, grid, waterLOD));
	return grid;
}
} // namespace

TEST_CASE("water detail: the grid has 20 unit cells at Ultra High and 40 unit cells, half as many at most, below")
{
	for (int level = 0; level < 3; ++level)
	{
		CAPTURE(level);
		const WaterGeometry::StandingGrid coarse = gridOf(400, 400, level);
		CHECK(coarse.spacing == 40.0f);
		CHECK(coarse.vertices.size() == 11 * 11);
		CHECK(coarse.indices.size() == 10 * 10 * 6);
	}
	const WaterGeometry::StandingGrid fine = gridOf(400, 400, 3);
	CHECK(fine.spacing == 20.0f);
	CHECK(fine.vertices.size() == 21 * 21);
	CHECK(fine.indices.size() == 20 * 20 * 6);

	// 7980 x 6000: 200 x 151 = 30200 cells of 40 units (one more than the last whole cell in y) are above 30000, not above 60000
	CHECK(gridOf(7980, 6000, 2).spacing == 80.0f);
	// 7980 x 5940: 200 x 149 = 29800 fit
	CHECK(gridOf(7980, 5940, 2).spacing == 40.0f);
	// the same area in cells of 20 units: 400 x 298 = 119200, so Ultra High doubles once to the same cells
	CHECK(gridOf(7980, 5940, 3).spacing == 40.0f);
	CHECK(gridOf(7980, 6000, 3).spacing == 40.0f); // 30200 cells: Ultra High keeps them
}

TEST_CASE("water detail: Low looks for the L file, then the M file, Medium for the M file, before the authored one")
{
	CHECK(WaterGeometry::materialFileNames("WaterPlanePCA", 0) == Names{ "WaterPlanePCAL", "WaterPlanePCAM", "WaterPlanePCA" });
	CHECK(WaterGeometry::materialFileNames("WaterPlanePCA", 1) == Names{ "WaterPlanePCAM", "WaterPlanePCA" });
	CHECK(WaterGeometry::materialFileNames("WaterPlanePCA", 2) == Names{ "WaterPlanePCA" });
	CHECK(WaterGeometry::materialFileNames("WaterPlanePCA", 3) == Names{ "WaterPlanePCA" });
}

TEST_CASE("water detail: the technique is the level's, no higher than the authored name's own, down before up")
{
	CHECK(techniquesByLevel("PCA_U") == Names{ "PCA_L", "PCA_M", "PCA", "PCA_U" });
	// a name without a suffix is High's, and Ultra High's when that is wanted
	CHECK(techniquesByLevel("PCA") == Names{ "PCA_L", "PCA_M", "PCA", "PCA_U" });
	CHECK(techniquesByLevel("BumpSpecular") == Names{ "BumpSpecular_L", "BumpSpecular_M", "BumpSpecular", "BumpSpecular" });
	// the effect has no DefaultTechnique_M: the search goes down first
	CHECK(techniquesByLevel("DefaultTechnique") == Names{ "DefaultTechnique_L", "DefaultTechnique_L", "DefaultTechnique", "DefaultTechnique" });
	// an authored level caps the wanted one
	CHECK(techniquesByLevel("PCA_L") == Names{ "PCA_L", "PCA_L", "PCA_L", "PCA_L" });
	CHECK(techniquesByLevel("PCA_M") == Names{ "PCA_L", "PCA_M", "PCA_M", "PCA_M" });
	// nothing at or below the start: up
	CHECK(techniquesByLevel("Sea_L", { "Sea", "Sea_U" }) == Names{ "Sea", "Sea", "Sea", "Sea" });
	CHECK(techniquesByLevel("Sea", { "Sea_U" }) == Names{ "Sea_U", "Sea_U", "Sea_U", "Sea_U" });
	CHECK(techniquesByLevel("Sea", { "Lake" }) == Names{ "", "", "", "" });
}

TEST_CASE("water detail: a river's minimum level is the exact name's, and any other name leaves the river at every level")
{
	auto minimum = [](const char *name) {
		RiverArea river;
		river.minimumWaterLod = name;
		return WaterGeometry::minimumWaterLOD(river);
	};
	CHECK(minimum("Low") == 0);
	CHECK(minimum("Medium") == 1);
	CHECK(minimum("High") == 2);
	CHECK(minimum("UltraHigh") == 3);
	CHECK(minimum("") == -1);
	CHECK(minimum("VeryHigh") == -1);
}

TEST_CASE("water detail: the Custom level takes WaterLOD from Options.ini")
{
	const char *const names[] = { "Low", "Medium", "High", "UltraHigh" };
	for (int level = 0; level < 4; ++level)
	{
		CAPTURE(level);
		OptionPreferences prefs;
		prefs.parse(std::string("WaterLOD = ") + names[level] + "\n");
		GameLODManager lod;
		lod.setCustomFromPreferences(prefs);
		REQUIRE(lod.setStaticLODLevel(GameLODManager::kCustomLevel, prefs));
		CHECK(lod.state().waterLOD == level);
	}
}
