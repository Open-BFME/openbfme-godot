// OpenBFME unit tests. GPL-3.0.
// The Options menu's Model Detail (ModelLOD, stop S-3402): which model file a StaticModelLODMode draw module shows, the modules the lowest detail leaves out
// (MinLODRequired, RW 0x679FD7), and the low-detail trees, which must not reach the simulation. The expected values are the rules of BFME2 0x4B2BA3 = RW
// 0x4B24C4 (Low 2, Medium 1, else 0) and BFME1 0x761D20 / 0x7739F0 ("M" / "L", the plain model when the file is missing). No retail file is read.

#include "doctest.h"

#include "CombatTestUtil.h"
#include "ObjectTestUtil.h"
#include "W3DDrawTestUtil.h"
#include "W3dSynth.h"

#include "GameClient/Drawable.h"
#include "GameClient/GameLODManager.h"
#include "GameClient/MapObjectDrawables.h"
#include "GameClient/OptionPreferences.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDrawModules.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DScriptedModelDraw.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/TerrainTrees.h"
#include "GameLogic/MapObjectLoop.h"

#include <cctype>
#include <memory>
#include <string>
#include <vector>

using namespace w3dsynth;

namespace
{
void addModel(MemoryFileSource &fs, const std::string &name)
{
	std::vector<std::uint8_t> bytes;
	SynthMesh body;
	body.Vertices = { { 0, 0, 0 }, { 1, 0, 0 }, { 1, 1, 0 } };
	body.Triangles = { 0, 1, 2 };
	body.Container = name.c_str();
	body.Name = "BODY";
	append(bytes, meshChunk(body));
	append(bytes, hlodChunk(name.c_str(), "ABUNIT_SKL", { { name + ".BODY", 0 } }));
	std::string lower = name;
	for (char &c : lower)
	{
		c = (char)std::tolower((unsigned char)c);
	}
	fs.Add("art\\w3d\\ab\\" + lower + ".w3d", bytes);
}

// ABUNIT_SKN with its "M" and "L" files, ABUNIT_DEAD with neither
struct Models
{
	MemoryFileSource fs;
	std::unique_ptr<WW3DAssetManager> assets;
	Models()
	{
		fs.Add("art\\w3d\\ab\\abunit_skl.w3d", hierarchyChunk("ABUNIT_SKL", { pivot("ROOTTRANSFORM", 0xFFFFFFFFu, 0, 0, 0) }));
		for (const char *name : { "ABUNIT_SKN", "ABUNIT_SKNM", "ABUNIT_SKNL", "ABUNIT_DEAD" })
		{
			addModel(fs, name);
		}
		assets = std::make_unique<WW3DAssetManager>(fs);
	}
};

const char *const kUnits =
	"Object DetailUnit\n"
	"  Draw = W3DScriptedModelDraw ModuleTag_Body\n"
	"    StaticModelLODMode = Yes\n"
	"    DefaultModelConditionState\n      Model = ABUNIT_SKN\n      Skeleton = ABUNIT_SKL\n    End\n"
	"    ModelConditionState = DYING\n      Model = ABUNIT_DEAD\n      Skeleton = ABUNIT_SKL\n    End\n"
	"  End\n"
	"  Draw = W3DScriptedModelDraw ModuleTag_Plain\n"
	"    DefaultModelConditionState\n      Model = ABUNIT_SKN\n      Skeleton = ABUNIT_SKL\n    End\n"
	"  End\n"
	"  Draw = W3DScriptedModelDraw ModuleTag_Extra\n"
	"    MinLODRequired = Medium\n"
	"    DefaultModelConditionState\n      Model = ABUNIT_DEAD\n      Skeleton = ABUNIT_SKL\n    End\n"
	"  End\n"
	"End\n";

struct Unit
{
	Models models;
	objtest::World w;
	std::unique_ptr<DrawServices> services;
	std::unique_ptr<Drawable> drawable;
	std::vector<std::string> problems;

	explicit Unit(int modelLOD)
	{
		W3DDrawModules::registerTypedDrawModuleData(w.modules);
		const std::string error = w.load(kUnits);
		REQUIRE_MESSAGE(error.empty(), error);
		services = std::make_unique<DrawServices>(*models.assets, w.modules, W3DLuaDrawScriptHost::Options{});
		services->modelLOD = modelLOD;
		const ThingTemplate *tt = w.things.findTemplate("DetailUnit");
		REQUIRE(tt);
		drawable = std::make_unique<Drawable>(*services, tt, (DrawableID)1, (ObjectID)1, std::vector<ClientEvent::ClientModule>{}, problems);
		REQUIRE(drawable->entries().size() == 3);
	}
	std::string shown(size_t entry) const
	{
		const DrawEntry &e = drawable->entries()[entry];
		if (!e.draw)
		{
			return std::string();
		}
		const W3DDrawFrame f = e.draw->frame();
		return f.model ? f.modelName : "no model " + f.modelName;
	}
};
} // namespace

TEST_CASE("model detail: Low and Medium draw the L and M files of a StaticModelLODMode module, a missing file and every other module the plain model")
{
	const struct
	{
		int modelLOD;
		const char *body;
	} rows[] = { { 0, "ABUNIT_SKNL" }, { 1, "ABUNIT_SKNM" }, { 2, "ABUNIT_SKN" }, { 3, "ABUNIT_SKN" } };
	for (const auto &row : rows)
	{
		CAPTURE(row.modelLOD);
		Unit u(row.modelLOD);
		CHECK(u.problems.empty());
		CHECK(u.shown(0) == row.body);
		CHECK(u.shown(1) == "ABUNIT_SKN"); // no StaticModelLODMode
		W3DDrawPoseView view;
		u.drawable->entries()[0].draw->poseView(view);
		CHECK(*view.modelName == row.body); // what the instancer reads
		const std::string *const first = view.modelName;
		u.drawable->entries()[0].draw->setModelConditionFlags(drawtest::flagsOf({ "DYING" }));
		CHECK(u.shown(0) == "ABUNIT_DEAD"); // it has no M or L file
		u.drawable->entries()[0].draw->poseView(view);
		CHECK(view.modelName != first); // the instancer compares the address to see a model change
		u.drawable->entries()[0].draw->setModelConditionFlags(ModelConditionFlags());
		u.drawable->entries()[0].draw->poseView(view);
		CHECK(view.modelName == first);
		CHECK(u.drawable->entries()[0].draw->errors().empty());
	}
}

TEST_CASE("model detail: MinLODRequired leaves a draw module out at the lowest detail only")
{
	Unit low(0);
	CHECK(low.drawable->entries()[2].kind == W3D_DRAWKIND_NOT_DRAWN);
	CHECK_FALSE(low.drawable->entries()[2].draw);
	CHECK(low.drawable->entries()[2].tag == "ModuleTag_Extra");
	for (int modelLOD : { 1, 2, 3 })
	{
		CAPTURE(modelLOD);
		CHECK(Unit(modelLOD).shown(2) == "ABUNIT_DEAD");
	}
}

TEST_CASE("model detail: the low-detail trees are drawn only; the simulation's trees are the placed ones at every detail level")
{
	combattest::CombatWorld world;
	W3DDrawModules::registerTypedDrawModuleData(world.w.modules);
	const auto tree = [](const char *name, const char *rows) {
		return std::string("Object ") + name + "\n  KindOf = TREE IMMOBILE\n" + rows + "  Draw = W3DTreeDraw ModuleTag_01\n    ModelName = " + name + "\n  End\nEnd\n";
	};
	const std::string error = world.w.load(tree("DetailTree", "  IsGrabbable = Yes\n  IsHarvestable = Yes\n  SupplyOverride = 7\n") +
			tree("DetailTreeGrabOnly", "  IsGrabbable = Yes\n  IsHarvestable = No\n  SupplyOverride = 5\n") + tree("DetailLow", "  IsHarvestable = Yes\n  SupplyOverride = 90\n") +
			tree("DetailLowNoGrab", "  IsHarvestable = Yes\n  SupplyOverride = 91\n") + tree("DetailLowNoHarvest", "  SupplyOverride = 92\n"),
		INI_LOAD_OVERWRITE, "detail_trees.ini");
	REQUIRE_MESSAGE(error.empty(), error);

	LoadedMap map;
	for (const char *name : { "DetailTree", "DetailTreeGrabOnly" })
	{
		MapObject o;
		o.m_objectName = name;
		o.m_location = { 40.0f + 40.0f * (float)map.chunks.objects.size(), 40.0f, 0.0f };
		map.chunks.objects.push_back(o);
	}
	map.heightMap.m_width = map.heightMap.m_height = 32;
	map.heightMap.m_dataSize = 32 * 32;
	map.heightMap.m_data.assign(32 * 32, 256);
	TerrainLogic terrain;
	std::vector<std::string> problems;
	terrain.init(map.heightMap, map.chunks, &problems);
	REQUIRE(problems.empty());
	world.logic->setTerrain(&terrain);
	MapObjectOptions options;
	options.useLowLODTrees = true;
	options.lowLodTreeName = "DetailLow";
	options.lowLodTreeNameNoGrab = "DetailLowNoGrab";
	options.lowLodTreeNameNoHarvest = "DetailLowNoHarvest";

	for (int modelLOD : { 0, 3 })
	{
		CAPTURE(modelLOD);
		options.staticLODLevel = modelLOD;
		MapObjectDrawables classified;
		MapObjectCreation::build(map, "detail", world.w.things, terrain, options, classified);
		REQUIRE(classified.drawables.size() == 2);
		CHECK(classified.drawables[0].info->name == (modelLOD == 0 ? "DetailLow" : "DetailTree"));
		CHECK(classified.drawables[1].info->name == (modelLOD == 0 ? "DetailLowNoHarvest" : "DetailTreeGrabOnly"));
		MapObjectLoop::create(*world.logic, map, classified, nullptr);
		const std::vector<TerrainTrees::Record> &records = world.logic->trees().records();
		REQUIRE(records.size() == 2);
		CHECK(records[0].tmpl->getName() == "DetailTree");
		CHECK(records[0].value == 7);
		CHECK(records[0].grabbable);
		CHECK(records[0].harvestable);
		CHECK(records[1].tmpl->getName() == "DetailTreeGrabOnly");
		CHECK(records[1].value == 5);
		CHECK(records[1].grabbable);
		CHECK_FALSE(records[1].harvestable);
	}
	world.logic->setTerrain(nullptr);
}

TEST_CASE("model detail: Custom's ModelLOD reaches the renderer, and the Options screen offers the row")
{
	for (int modelLOD = 0; modelLOD < 4; ++modelLOD)
	{
		const AdvancedOptionInfo &row = GameLODManager::advancedOption(0);
		CAPTURE(row.choices[modelLOD]);
		OptionPreferences prefs;
		prefs.parse(std::string("StaticGameLOD = Custom\nModelLOD = ") + row.choices[modelLOD] + "\n");
		GameLODManager lod;
		lod.init(prefs);
		CHECK(lod.state().modelLOD == modelLOD);
		CHECK(W3DScriptedModelDraw::lodNumberOf(lod.state().modelLOD) == (modelLOD == 0 ? 2 : modelLOD == 1 ? 1 : 0));
	}
	CHECK(GameLODManager::advancedOptionDrawn(0));
}
